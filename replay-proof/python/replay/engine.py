"""Replay's Python engine for the proof (REPLAY.md).

Runs one recording in one view:

- surface: the harness makes each top-level call on the real API under test
  and checks its result; `calls` are ignored, except that a result written as
  a call stands for that call's result.
- implementation: the import hook (hook.py) also routes every call into a
  function named in `calls` or a result written as a call to intercept(),
  which checks its receiver, arguments and order, calls the real function,
  and plays the call back when it raises the not-implemented signal.

Returned objects are bound with `set` or copied with `copied`, and checked by
`check` calls on the object (REPLAY.md "Returned objects"); a played-back
call returns an object made with object.__new__, or raises an exception made
as REPLAY.md "Played-back exceptions" says.

The first failure ends the run.  The result follows REPLAY.md's result
protocol; `played_back`, `real_calls`, `confirmed`, `checks_run` and
`checks_skipped` are extra diagnostics.
"""

import builtins
import copy
import inspect
import json
import math
import operator
import os
import re
import sys
import threading
import types
import typing

from replay import NotImplemented as ReplayNotImplemented
from replay.hook import FREE

ENGINE_DIR = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.getcwd())  # the repository root, where the runner runs
MISSING = object()


class Stop(BaseException):
  """Unwinds the code under test after the first failure.

  A BaseException, so the code under test's own `except Exception` can't
  catch it.
  """


class RecordingError(BaseException):
  """The recording is invalid, or names something the code doesn't have: ERROR.

  A BaseException too, since it can be raised while the code under test runs.
  """


def without_notes(value):
  """A recording value with every `note` removed: free text Replay ignores."""
  if isinstance(value, dict):
    return {k: without_notes(v) for k, v in value.items() if k != 'note'}
  if isinstance(value, list):
    return [without_notes(v) for v in value]
  return value


def load_recording(path):
  """Return (configuration record, top-level records) from a JSONL file."""
  records = []
  with open(path, encoding='utf-8') as f:
    for number, line in enumerate(f, 1):
      if line.strip():
        try:
          records.append(without_notes(json.loads(line)))
        except json.JSONDecodeError as e:
          raise RecordingError(f'recording line {number}, column {e.colno}: {e.msg}') from e
  if not records:
    raise RecordingError('the recording is empty')
  return records[0], records[1:]


def is_call(form):
  """Whether a result form is a result written as a call."""
  return isinstance(form, dict) and 'fn' in form


def uses_move(value):
  """Whether a recording value declares a move anywhere."""
  if isinstance(value, dict):
    return 'moved' in value or any(uses_move(v) for v in value.values())
  if isinstance(value, list):
    return any(uses_move(v) for v in value)
  return False


def same_value(expected, actual):
  """Exact comparison of a JSON value with a Python value."""
  if isinstance(expected, bool) or isinstance(actual, bool):
    return type(expected) is type(actual) and expected == actual
  if isinstance(expected, (int, float)):
    return type(actual) is type(expected) and expected == actual
  if expected is None:
    return actual is None
  if isinstance(expected, str):
    return isinstance(actual, str) and expected == actual
  if isinstance(expected, list):
    return (isinstance(actual, list) and len(actual) == len(expected)
            and all(same_value(e, a) for e, a in zip(expected, actual)))
  return False


FORM_KEYS = ('set', 'get', 'copied', 'moved', 'fn', 'obj')
QUALIFIERS = ('type', 'epsilon', 'compare')
QUALIFIED = re.compile(r'^[A-Za-z_]\w*(?:\.[A-Za-z_]\w*)*$')
PLACEHOLDERS = ('actual', 'expected', 'value')
OPERATORS = {'<': operator.lt, '<=': operator.le, '>': operator.gt, '>=': operator.ge,
             '==': operator.eq, '!=': operator.ne}


def is_typed(form):
  """Whether a form is a value written with `type`, `epsilon` or `compare` (REPLAY.md "Values")."""
  return (isinstance(form, dict) and any(k in form for k in QUALIFIERS)
          and not any(k in form for k in FORM_KEYS))


def type_only(form):
  """Whether a form is a type alone, such as {"type": "Less"}: unchecked where Replay checks, built with no
  arguments where Replay passes one (REPLAY.md "Arguments")."""
  return (isinstance(form, dict) and 'type' in form and not any(
      k in form for k in ('value', 'expected', 'pargs', 'epsilon', 'compare') + FORM_KEYS))


def is_symbol(form):
  """Whether a form is a constant written by its name, {"symbol": ...}."""
  return isinstance(form, dict) and 'symbol' in form


def placeholder(form):
  """'actual', 'expected' or 'value' for a placeholder such as {"use": "actual"}, else None."""
  if not (isinstance(form, dict) and 'use' in form):
    return None
  if len(form) != 1 or form['use'] not in PLACEHOLDERS:
    raise RecordingError(f'{json.dumps(form)}: "use" stands for "actual", "expected" or "value", and nothing '
                         'else')
  return form['use']


def dicts(value):
  """Every dict in a recording value, outermost first."""
  if isinstance(value, dict):
    yield value
    for v in value.values():
      yield from dicts(v)
  elif isinstance(value, list):
    for v in value:
      yield from dicts(v)


def compare_calls(form):
  """A form's `compare` as a list: its one call, or its list of calls."""
  cmp = form['compare']
  return cmp if isinstance(cmp, list) else [cmp]


def check_forms(rec, number):
  """A `symbol` or `compare` anywhere in a record must be well formed: ERROR otherwise."""
  for form in dicts(rec):
    if 'symbol' in form and (len(form) != 1 or not isinstance(form['symbol'], str)
                             or not QUALIFIED.match(form['symbol'])):
      raise RecordingError(f'recording line {number}: {json.dumps(form)}: a symbol is a qualified '
                           'name and nothing else')
    if 'compare' not in form:
      continue
    if not compare_calls(form):
      raise RecordingError(f'recording line {number}: {json.dumps(form)}: a compare list needs at '
                           'least one call')
    for cmp in compare_calls(form):
      fn = cmp.get('fn') if isinstance(cmp, dict) else None
      if not isinstance(fn, str) or not (fn in OPERATORS or QUALIFIED.match(fn)):
        raise RecordingError(f'recording line {number}: compare {json.dumps(cmp)}: "fn" must name a '
                             'function or a comparison operator, and nothing else')
      if fn in OPERATORS and (len(cmp.get('pargs', [])) != 2 or cmp.get('nargs')):
        raise RecordingError(f'recording line {number}: compare {fn}: an operator takes exactly two '
                             'pargs, the left-hand side first')
      if 'result' not in cmp:
        raise RecordingError(f'recording line {number}: compare {json.dumps(cmp)}: its "result" says '
                             'what the call must return')
      for a in cmp.get('pargs', []):
        try:
          placeholder(a)  # a "use" standing for anything else is an ERROR before the run
        except RecordingError as e:
          raise RecordingError(f'recording line {number}: {e}') from None
      if isinstance(cmp['result'], dict) and any(k in cmp['result'] for k in FORM_KEYS):
        raise RecordingError(f'recording line {number}: compare {json.dumps(cmp)}: the proof handles a '
                             'value, or a compare of its own, as its result')


def jsonable(value):
  """A value as it can appear in a result file."""
  try:
    json.dumps(value)
    return value
  except TypeError:
    return f'<{type(value).__name__} at {id(value):#x}>'


def frame_list(frame):
  """Frames of the code under test, innermost first, from a frame object.

  Only those under the repository root and outside Replay: a failure found by
  the harness's own checks has none, rather than the standard library's.
  """
  frames = []
  while frame is not None:
    name = frame.f_code.co_filename  # "<frozen runpy>" for a frozen module: no file
    path = os.path.abspath(name)
    if not name.startswith('<') and path.startswith(ROOT) and not path.startswith(ENGINE_DIR):
      frames.append({'file': path, 'line': frame.f_lineno, 'column': None,
                     'function': frame.f_code.co_qualname})
    frame = frame.f_back
  return frames


def raise_site(exc):
  """The innermost frame of an exception's traceback."""
  tb = exc.__traceback__
  while tb.tb_next is not None:
    tb = tb.tb_next
  return tb.tb_frame


class Engine:
  """Playback and verification state for one recording in one view."""

  def __init__(self, recording_path, view):
    if view not in ('surface', 'implementation'):
      raise RecordingError(f'unknown view {view!r}')
    self.config, self.records = load_recording(recording_path)
    for number, rec in enumerate(self.records, 2):
      check_forms(rec, number)
      if uses_move(rec):
        raise RecordingError(f'recording line {number}: "moved" needs a language with a standard way '
                             'to move objects, and Python has none')
    self.view = view
    self.names = {}           # plain and dotted names -> bound object or value
    self.failure = None
    self.verified = 0
    self.played_back = 0
    self.real_calls = 0
    self.confirmed = 0        # copies confirmed
    self.checks_run = 0
    self.checks_skipped = 0   # check calls that raised the not-implemented signal
    self.depth = 0            # > 0 while an intercepted function's own code runs
    self.internal = False     # True while Replay itself calls the code (check calls)
    self.own = None           # (owner, attribute) of the top-level call Replay is making, until its wrapper
    self.copies_made = {}     # name -> the copy a top-level {"copied": name} argument made in this record
    self.top = None           # index of the running top-level record
    self.expected = []        # its calls, then a result written as a call
    self.cursor = 0           # next entry of self.expected
    self.result_call = None   # index in self.expected of the result written as a call
    self.result_value = MISSING
    self.members = []         # dotted names bound in this record, checked when it ends
    self.copies = []          # (dotted name, source, call label) copied in this record
    self.namespace = {}       # what the recording's imports bound: its names resolve here
    self.compare_index = None  # the call of a compare list a value failed, for the report

  # -- set-up -----------------------------------------------------------------

  def implementation(self):
    return self.view == 'implementation'

  def intercepted(self):
    """Identifiers of the functions the implementation view intercepts."""
    ids = set()
    for rec in self.records:
      entries = list(rec.get('calls', []))
      if is_call(rec.get('result')):
        entries.append(rec['result'])
      ids.update(e['fn'] for e in entries)
    return ids

  def expected_interactions(self):
    count = len(self.records)
    if self.implementation():
      for rec in self.records:
        count += len(rec.get('calls', [])) + (1 if is_call(rec.get('result')) else 0)
    return count

  def lookup_name(self, dotted):
    """What a dotted name means after the recording's imports, or MISSING."""
    first, *rest = dotted.split('.')
    value = self.namespace.get(first, getattr(builtins, first, MISSING))
    for part in rest:
      if value is MISSING:
        break
      value = getattr(value, part, MISSING)
    return value

  def resolve(self, fid):
    """(owner, attribute) for an identifier: a class's function, such as Stack.push, or a free function,
    such as less or chooser.less, whose owner is its module; ERROR if unknown."""
    owner_name, _, attr = fid.rpartition('.')
    if owner_name:
      owner = self.lookup_name(owner_name)
      if isinstance(owner, type) and attr in vars(owner):
        return owner, attr
      if isinstance(owner, types.ModuleType) and inspect.isfunction(vars(owner).get(attr)):
        return owner, attr
    else:
      fn = self.lookup_name(attr)
      module = sys.modules.get(getattr(fn, '__module__', None) or '')
      if inspect.isfunction(fn) and module is not None and vars(module).get(fn.__name__) is fn:
        return module, fn.__name__
    raise RecordingError(f'{fid} is not a function the recording\'s imports make visible')

  def class_named(self, name):
    """A class the recording's imports make visible, or a built-in one; ERROR if unknown."""
    cls = self.lookup_name(name)
    if not isinstance(cls, type):
      raise RecordingError(f'{name} is not a class the recording\'s imports make visible')
    return cls

  def wrap(self, ids):
    """Wrap, through their names, intercepted functions the import hook didn't reach. A free function the
    imports bound by name before it was wrapped is rebound to the wrapper."""
    from replay import hook  # pylint: disable=import-outside-toplevel
    for fid in ids:
      owner, attr = self.resolve(fid)
      free = isinstance(owner, types.ModuleType)
      original = vars(owner)[attr]
      hook.wrap_function(owner, attr, fid, self, free)
      if free:
        for name, bound in list(self.namespace.items()):
          if bound is original:
            self.namespace[name] = vars(owner)[attr]

  def symbol(self, name):
    """The constant a `symbol` names after the recording's imports; ERROR if there is none."""
    value = self.lookup_name(name)
    if value is MISSING:
      raise RecordingError(f'{name} is not a name the recording\'s imports make visible')
    return value

  def comparer(self, name):
    """The function a `compare` names after the recording's imports, or its operator; ERROR if there is none."""
    if name in OPERATORS:
      return OPERATORS[name]
    fn = self.lookup_name(name)
    if not callable(fn):
      raise RecordingError(f'compare: {name} is not a function the recording\'s imports make visible')
    return fn

  def value(self, form):
    """The Python value a recorded value stands for; forms nest (REPLAY.md "Values")."""
    if is_symbol(form):
      return self.symbol(form['symbol'])
    if is_typed(form):
      return self.build_value(form, 'value' if 'value' in form else 'expected')
    if isinstance(form, dict) and 'get' in form:
      return self.get(form['get'])
    if isinstance(form, list):
      return [self.value(e) for e in form]
    if isinstance(form, dict):
      return {k: self.value(v) for k, v in form.items()}
    return form

  def build_value(self, form, key):
    """A typed form's value: T(v) from `key`, or T(*pargs); an `epsilon` form's number; a function, for
    {"type": "function", "value": "less"}."""
    if 'type' not in form:
      return self.value(form.get(key))
    if form['type'] == 'function':  # a function passed as a value (REPLAY.md "Arguments")
      fn = self.lookup_name(form[key]) if isinstance(form.get(key), str) else MISSING
      if not callable(fn):
        raise RecordingError(f'{json.dumps(form)}: "{key}" must name a function the recording\'s imports '
                             'make visible')
      return fn
    cls = self.class_named(form['type'])
    if 'pargs' in form:
      return cls(*[self.value(a) for a in form['pargs']])
    if key not in form:
      return None
    return cls(self.value(form[key]))

  def typed_matches(self, form, actual, key):
    """Whether a value matches a typed form's `key`: its type exactly, then by `compare`, within
    `epsilon`, or by value; a function, by being that function."""
    if form.get('type') == 'function':
      return actual is self.build_value(form, key) if key in form else callable(actual)
    cls = self.class_named(form['type']) if 'type' in form else None
    if cls is not None and type(actual) is not cls:
      return False
    if 'compare' in form and (key == 'expected' or 'expected' not in form):
      return self.compare_matches(form, actual, key)
    if 'epsilon' in form:
      return (isinstance(actual, (int, float)) and not isinstance(actual, bool)
              and abs(actual - form[key]) <= form['epsilon'])
    if cls is None:  # an in/out parameter's value going in, beside a compare of its expected: equality,
      return self.matches(form[key], actual)  # or the compare of its own, when `value` is written with one
    if key not in form and 'pargs' not in form:
      return True
    want = self.build_value(form, key)
    if cls is float and math.isnan(want):
      return math.isnan(actual)
    return actual == want

  def compare_matches(self, form, actual, key):
    """Whether every call in a form's `compare`, its placeholders filled in, returns what its `result` says.

    `{"use": "actual"}` stands for the actual value, and `{"use": "expected"}` or
    `{"use": "value"}` for the form's own value under that key. A comparator
    can't be played back, so one that raises the not-implemented signal is a
    FAIL, as at the surface; any other exception from it is an ERROR. In a
    list, the first call that fails is noted for the report.
    """
    self.compare_index = None
    calls = compare_calls(form)
    for index, cmp in enumerate(calls, 1):

      def arg(a, cmp=cmp):
        kind = placeholder(a)
        if kind == 'actual':
          return actual
        if kind is not None:
          if kind not in form:
            raise RecordingError(f'compare {cmp["fn"]}: {{"use": "{kind}"}} names a "{kind}" the form '
                                 'doesn\'t have')
          return self.build_value(form, kind)
        return self.value(a)

      fn = self.comparer(cmp['fn'])
      args = [arg(a) for a in cmp.get('pargs', [])]
      kwargs = {k: arg(v) for k, v in cmp.get('nargs', {}).items()}
      was, self.internal = self.internal, True
      try:
        got = fn(*args, **kwargs)
      except ReplayNotImplemented as e:
        self.internal = was
        site = raise_site(e)
        name = site.f_code.co_qualname
        self.fail('not_implemented', f'{name} is not implemented', None, None, {'fn': name},
                  frame_list(site))
      except Exception as e:  # pylint: disable=broad-except
        raise RecordingError(f'compare {cmp["fn"]} raised {type(e).__name__}: {e}') from e
      finally:
        self.internal = was
      if not self.result_matches(cmp['result'], got):
        if isinstance(form['compare'], list):
          self.compare_index = index
        return False
    return True

  def self_check(self, form, value, call):
    """Before a played-back value goes to the code under test: it must pass its form's own `compare`, or the
    recording contradicts itself (REPLAY.md "Values"). A real value is checked by the `compare` itself."""
    if not isinstance(form, dict) or 'compare' not in form or 'expected' not in form:
      return
    if not self.compare_matches(form, value, 'expected'):
      where = '' if self.compare_index is None else f' (call {self.compare_index} of the list)'
      raise RecordingError(f'recording line {self.top + 2}, call {call}: {json.dumps(form["expected"])} fails '
                           f'its own compare{where}')

  def result_matches(self, form, actual):
    """Whether a compare call's result matches its `result`: a value, or a compare of its own."""
    if is_typed(form):
      return self.typed_matches(form, actual, 'expected')
    return self.plain_matches(form, actual)

  def plain_matches(self, form, actual):
    """Whether a value matches a plain form: the constant a `symbol` names, an array whose elements are
    each a position of their own, as `[{"get": "b1"}, 3]` (REPLAY.md "Result"), or a JSON value, exactly."""
    if is_symbol(form):
      want = self.symbol(form['symbol'])
      return type(actual) is type(want) and actual == want
    if isinstance(form, list):
      return (isinstance(actual, list) and len(actual) == len(form)
              and all(self.matches(e, a) for e, a in zip(form, actual)))
    return same_value(form, actual)

  def check_names(self):
    """Every function, class and constant a record names must exist: ERROR otherwise."""
    def check_entry(entry):
      self.resolve(entry['fn'])
      result = entry.get('result')
      if is_call(result):
        check_entry(result)
      if isinstance(result, dict):
        for chk in result.get('check', []):
          self.resolve(chk['fn'])
        if 'type' in result:
          self.class_named(result['type'])
      if 'exception' in entry:
        self.exception_class(entry['exception'])
      for call in entry.get('calls', []):
        check_entry(call)
    for rec in self.records:
      check_entry(rec)
      for form in dicts(rec):
        if 'symbol' in form:
          self.symbol(form['symbol'])
        if 'compare' in form:
          for cmp in compare_calls(form):
            self.comparer(cmp['fn'])

  # -- failures and results -----------------------------------------------------

  def fail(self, reason, message, call=None, expected=None, actual=None, frames=None, check=None):
    """Record the failure, unless one came first, and unwind the code under test."""
    self.record_failure(reason, message, call, expected, actual,
                        frames if frames is not None else frame_list(sys._getframe(1)), check)
    raise Stop()

  def record_failure(self, reason, message, call, expected, actual, frames, check=None):
    """Record a failure, unless one came first. On a thread the code under test started, a failure
    unwinds only that thread (REPLAY.md "Behavioural boundaries"), and the call waiting for it may then
    fail some other way, which mustn't replace it."""
    if self.failure is not None:
      return
    failure = {'reason': reason, 'message': message}
    if self.top is not None:
      failure['interaction'] = self.top + 1
    if call is not None:
      failure['call'] = call
    if check is not None:
      failure['check'] = check
    if self.compare_index is not None:
      failure['compare'] = self.compare_index
    if expected is not None:
      failure['expected'] = expected
    if actual is not None:
      failure['actual'] = actual
    failure['stack'] = frames
    self.failure = failure

  def thread_exception(self, args):
    """threading.excepthook while a run lasts: an exception that ends a thread the code under test started.
    Stop ends it quietly, its failure recorded; the not-implemented signal there, with no wrapper to play
    the call back, is the run's FAIL, as at the surface; anything else is Python's to report."""
    if issubclass(args.exc_type, Stop):
      return
    if issubclass(args.exc_type, ReplayNotImplemented):
      site = raise_site(args.exc_value)
      fn = site.f_code.co_qualname
      self.record_failure('not_implemented', f'{fn} is not implemented', None, None, {'fn': fn},
                          frame_list(site))
      return
    self.python_thread_hook(args)

  def result(self):
    out = {'status': 'PASS' if self.failure is None else 'FAIL',
           'verified': self.verified,
           'expected_interactions': self.expected_interactions(),
           'played_back': self.played_back, 'real_calls': self.real_calls,
           'confirmed': self.confirmed, 'checks_run': self.checks_run,
           'checks_skipped': self.checks_skipped}
    if self.failure is not None:
      out.update(self.failure)
    return out

  # -- names and values ---------------------------------------------------------

  def get(self, name):
    """What a name refers to. A dotted name reads the member as it is now."""
    owner, dot, member = name.partition('.')
    if dot and owner in self.names:
      held = getattr(self.names[owner], member, MISSING)
      if held is not MISSING:
        return held
    if name not in self.names:
      raise RecordingError(f'{name} is used before it is bound')
    return self.names[name]

  def bind(self, name, value, how='the call returned'):
    """Bind a name; a dotted one is checked when the record ends."""
    self.names[name] = value
    if '.' in name:
      self.members.append((name, how))

  def argument(self, form):
    """The value the harness passes: in, typed, or an out or in/out container it checks afterwards."""
    if isinstance(form, dict) and 'get' in form:
      return self.get(form['get'])
    if isinstance(form, dict) and 'copied' in form:  # a copy of a bound object, the harness's own
      made = copy.copy(self.get(form['copied']))
      self.copies_made[form['copied']] = made  # calls on it are listed under the name (REPLAY.md "Names")
      return made
    if isinstance(form, dict) and 'set' in form:  # out or in/out: a container the function fills
      if 'value' in form:
        return self.build_value(form, 'value')
      empty = self.build_value(form, 'expected') if 'type' in form else form.get('expected')
      return type(empty)() if isinstance(empty, (list, dict, set)) else None
    if type_only(form):  # a value of its type, such as a callable object, built with no arguments
      return self.build_value(dict(form, pargs=[]), 'value')
    return self.value(form)

  def matches(self, form, actual):
    """Whether an actual argument matches its recorded form."""
    if isinstance(form, dict) and 'get' in form:
      want = self.get(form['get'])
      return want is actual if not isinstance(want, (int, float, str, bool, type(None))) \
          else same_value(want, actual)
    if isinstance(form, dict) and 'copied' in form:  # checked by check_copies, as copy_mismatch
      return True
    if isinstance(form, dict) and 'set' in form:  # out or in/out: only what goes in is checked here
      if 'value' not in form:
        return True
      if any(k in form for k in QUALIFIERS):
        return self.typed_matches(form, actual, 'value')
      return self.matches(form['value'], actual)  # a form of its own, such as one with a compare
    if is_typed(form):
      return self.typed_matches(form, actual, 'value')
    return self.plain_matches(form, actual)

  def out_matches(self, form, actual):
    """Whether an out parameter's value afterwards matches its `expected`."""
    if any(k in form for k in QUALIFIERS):
      return self.typed_matches(form, actual, 'expected')
    return self.plain_matches(form['expected'], actual)

  def check_copies(self, rec, args, call, actual):
    """Each argument recorded as a copy must not be the named object (REPLAY.md "Names")."""
    for k, form in enumerate(rec.get('pargs', [])):
      if isinstance(form, dict) and 'copied' in form and k < len(args):
        source = self.get(form['copied'])
        if args[k] is source or type(args[k]) is not type(source):
          what = 'is the named object itself' if args[k] is source else f'is a {type(args[k]).__name__}'
          self.fail('copy_mismatch', f'{rec["fn"]}: argument {k + 1} {what}, but the recording declares a '
                    f'copy of {form["copied"]}', call, {'copied': form['copied']}, actual)
        self.confirmed += 1

  def check_outs(self, rec, args, call):
    """After a real call: each out or in/out parameter against its `expected`; its name bound to it."""
    for k, form in enumerate(rec.get('pargs', [])):
      if isinstance(form, dict) and 'set' in form:
        if 'expected' in form and not self.out_matches(form, args[k]):
          self.fail('out_mismatch', f'parameter {k + 1}: expected {form["expected"]!r}, got '
                    f'{jsonable(args[k])!r}', call, form,
                    {'parameter': k + 1, 'value': jsonable(args[k])})
        self.names[form['set']] = args[k]

  def write_outs(self, rec, args, call):
    """After a played-back call: each out or in/out parameter's `expected` written into what was passed."""
    for k, form in enumerate(rec.get('pargs', [])):
      if isinstance(form, dict) and 'set' in form and 'expected' in form:
        target, value = args[k], self.build_value(form, 'expected')
        self.self_check(form, value, call)
        if isinstance(target, list):
          target[:] = value
        elif isinstance(target, (dict, set)):
          target.clear()
          target.update(value)
        else:
          raise RecordingError(f'parameter {k + 1}: an out value can be written only into a list, '
                               'dict or set')
        self.names[form['set']] = target

  def check_result(self, form, actual, call, check=None):
    """Check what a real call returned against its result form; bind, copy, check."""
    if form is MISSING:
      return
    got = {'result': jsonable(actual)}
    if isinstance(form, dict) and 'get' in form:
      if not self.matches(form, actual):
        self.fail('result_mismatch', f'expected the value bound to {form["get"]}, '
                  f'got {jsonable(actual)!r}', call, form, got, check=check)
      return
    if isinstance(form, dict) and ('set' in form or 'copied' in form):
      if 'expected' in form and not self.out_matches(form, actual):
        self.fail('result_mismatch', f'expected {form["expected"]!r}, got {jsonable(actual)!r}',
                  call, form, got, check=check)
      if 'type' in form and 'expected' not in form and type(actual) is not self.class_named(form['type']):
        self.fail('result_mismatch', f'expected a {form["type"]}, got a {type(actual).__name__}',
                  call, form, got, check=check)
      if 'set' in form:
        self.bind(form['set'], actual)
      else:
        self.copied(form['copied'], actual, call)
      self.run_checks(form, actual, call)
      return
    if not (self.typed_matches(form, actual, 'expected') if is_typed(form) else self.plain_matches(form, actual)):
      self.fail('result_mismatch', f'expected {form!r}, got {jsonable(actual)!r}',
                call, form, got, check=check)

  def copied(self, name, source, call):
    """Note a copy, which is checked when the record ends (REPLAY.md "Names")."""
    if '.' not in name:
      raise RecordingError(f'{name}: a Python copy needs a dotted name, which Replay can read back')
    self.copies.append((name, source, call))

  def run_checks(self, form, subject, call):
    """`check` calls: a real result's, on the object it returned (REPLAY.md "Returned objects"), or a
    top-level record's own, on any bound name, with no subject.

    In Python the returned object is the named one (`set`), or the one the
    code copies afterwards (`copied`), so calls on the name go to it.
    """
    if os.environ.get('REPLAY_CHECKS') == '0':
      return  # the controller's second run, which shows whether a check changed what the code sees
    name = form.get('set', form.get('copied'))
    for k, chk in enumerate(form.get('check', []), 1):
      obj_name = chk.get('obj', {}).get('get')
      target = subject if obj_name == name else self.get(obj_name)
      _, attr = self.resolve(chk['fn'])
      args = [self.argument(a) for a in chk.get('pargs', [])]
      kwargs = {key: self.argument(v) for key, v in chk.get('nargs', {}).items()}
      self.internal = True
      try:
        got = getattr(target, attr)(*args, **kwargs)
      except ReplayNotImplemented:
        self.checks_skipped += 1
        continue
      except Exception as e:  # pylint: disable=broad-except
        self.internal = False
        self.fail('unexpected_exception', f'check {k}: {chk["fn"]} raised {type(e).__name__}: {e}',
                  call, chk, {'exception': type(e).__name__}, check=k)
      finally:
        self.internal = False
      self.checks_run += 1
      self.check_result(chk.get('result', MISSING), got, call, check=k)

  def return_class(self, original):
    """The class a function's return annotation names, or None."""
    try:
      hint = typing.get_type_hints(original).get('return')
    except Exception:  # pylint: disable=broad-except
      return None
    return hint if isinstance(hint, type) else None

  def played_back_value(self, form, original, call):
    """What a played-back call returns for its result form."""
    if form is MISSING:
      return None
    if isinstance(form, dict) and 'get' in form:
      return self.get(form['get'])
    if is_typed(form):
      value = self.build_value(form, 'expected')
      self.self_check(form, value, call)
      return value
    if isinstance(form, dict) and ('set' in form or 'copied' in form):
      if 'expected' in form:
        value = self.build_value(form, 'expected')
        self.self_check(form, value, call)
      else:
        cls = self.class_named(form['type']) if 'type' in form else self.return_class(original)
        if cls is None:
          raise RecordingError(f'{original.__qualname__}: a played-back object needs a "type", '
                               'since the function has no return annotation')
        if inspect.isabstract(cls):
          raise RecordingError(f'{original.__qualname__}: a played-back {cls.__name__} is abstract; its '
                               '"type" must name a class that can be built')
        value = object.__new__(cls)  # no particular state: REPLAY.md "Returned objects"
      if 'set' in form:
        self.bind(form['set'], value)
      else:
        self.copied(form['copied'], value, call)
      return value
    return self.value(form)

  # -- exceptions -----------------------------------------------------------------

  def exception_class(self, form):
    """The class an `exception` names: a type, or a value of its type."""
    if isinstance(form, dict) and 'type' not in form:
      raise RecordingError(f'exception {form!r}: write it as its type, or as a value with "type" '
                           '(the constructor-call form is retired)')
    name = form['type'] if isinstance(form, dict) else form
    cls = self.class_named(name)
    if not issubclass(cls, BaseException):
      raise RecordingError(f'{name} is not an exception class')
    return cls

  def check_exception(self, rec, exc, call):
    """A real call raised: is it the expected exception, exactly?"""
    cls = self.exception_class(rec['exception'])
    actual = {'exception': type(exc).__name__, 'msg': str(exc)}
    if type(exc) is not cls:
      self.fail('exception_mismatch', f'expected {cls.__name__}, got {type(exc).__name__}: {exc}',
                call, {'exception': rec['exception']}, actual)
    if 'msg' in rec and str(exc) != rec['msg']:
      self.fail('exception_mismatch', f'expected the message {rec["msg"]!r}, got {str(exc)!r}',
                call, {'exception': rec['exception'], 'msg': rec['msg']}, actual)

  def played_back_exception(self, rec):
    """The exception a played-back call raises (REPLAY.md "Played-back exceptions")."""
    form = rec['exception']
    cls = self.exception_class(form)
    if isinstance(form, dict):  # a value of its type: the real constructor
      return self.build_value(form, 'value')
    if 'msg' in rec:
      return BaseException.__new__(cls, rec['msg'])
    return BaseException.__new__(cls)

  # -- the implementation view's interception -----------------------------------

  def intercept(self, fid, original, obj, args, kwargs):
    """One call into a function the recording names in `calls`; `obj` is FREE for a free function."""
    def invoke():
      return original(*args, **kwargs) if obj is FREE else original(obj, *args, **kwargs)
    if self.depth > 0 or self.top is None or self.internal:
      return invoke()   # an API's inside, init's calls, or a check
    if self.own is not None and self.resolve(fid) == self.own:
      self.own = None   # Replay's own top-level call: the calls made inside it are matched as usual
      return invoke()
    index = self.cursor
    label = 'result' if index == self.result_call else index + 1
    actual = {'fn': fid, 'pargs': [jsonable(a) for a in args]}
    if index >= len(self.expected):
      self.fail('unexpected_call', f'{fid} was called, but the recording expects no '
                'further call in this record', label, None, actual)
    exp = self.expected[index]
    ctor = fid.endswith('.__init__')
    if exp['fn'] != fid:
      self.fail('call_mismatch', f'expected {exp["fn"]}, got {fid}', label, exp, actual)
    if obj is FREE:
      if 'obj' in exp:
        raise RecordingError(f'{fid} is a free function: it takes no obj')
    elif not ctor and not self.matches(exp.get('obj', {}), obj) \
        and self.copies_made.get(exp.get('obj', {}).get('get')) is not obj:  # or the copy made of it
      self.fail('receiver_mismatch', f'{fid} was called on another object', label,
                exp, actual)
    want = exp.get('pargs', [])
    self.check_copies(exp, args, label, actual)
    if len(want) != len(args) or not all(self.matches(w, a) for w, a in zip(want, args)) \
        or exp.get('nargs', {}) != kwargs:
      self.fail('argument_mismatch', f'{fid} expected {want}, got {actual["pargs"]}',
                label, {'fn': exp['fn'], 'pargs': want}, actual)
    self.cursor += 1
    self.depth += 1
    try:
      result = invoke()
    except ReplayNotImplemented:
      self.depth -= 1
      if ctor:
        self.fail('not_implemented', f'constructor {fid} raised the not-implemented '
                  'signal', label, exp, actual)
      self.played_back += 1
      self.verified += 1
      if 'exception' in exp:
        raise self.played_back_exception(exp) from None
      self.write_outs(exp, args, label)
      value = self.played_back_value(exp.get('result', MISSING), original, label)
      if index == self.result_call:
        self.result_value = value
      return value
    except (Stop, RecordingError):
      self.depth -= 1
      raise
    except Exception as e:  # pylint: disable=broad-except
      self.depth -= 1
      if 'exception' not in exp:
        self.fail('unexpected_exception', f'{fid} raised {type(e).__name__}: {e}', label,
                  exp, dict(actual, exception=type(e).__name__))
      self.check_exception(exp, e, label)
      self.real_calls += 1
      self.verified += 1
      raise
    self.depth -= 1
    self.real_calls += 1
    if 'exception' in exp:
      self.fail('missing_exception', f'{fid} returned {jsonable(result)!r} instead of raising',
                label, {'exception': exp['exception']}, {'result': jsonable(result)})
    self.check_outs(exp, args, label)
    if ctor:
      self.bind(exp['ctor']['set'], obj, 'its constructor built')
    else:
      self.check_result(exp.get('result', MISSING), result, label)
    if index == self.result_call:
      self.result_value = result
    self.verified += 1
    return result

  # -- top-level records ----------------------------------------------------------

  def run_record(self, index, rec):
    """Make one top-level call and check it."""
    self.top = index
    result_form = rec.get('result', MISSING)
    self.expected = list(rec.get('calls', [])) if self.implementation() else []
    self.result_call = None
    self.result_value = MISSING
    if self.implementation() and is_call(result_form):
      self.result_call = len(self.expected)
      self.expected.append(result_form)
    self.cursor = 0
    self.members = []
    self.copies = []
    self.copies_made = {}
    owner, attr = self.resolve(rec['fn'])
    free = isinstance(owner, types.ModuleType)
    if free and 'obj' in rec:
      raise RecordingError(f'{rec["fn"]} is a free function: it takes no obj')
    args = [self.argument(a) for a in rec.get('pargs', [])]
    kwargs = {k: self.argument(v) for k, v in rec.get('nargs', {}).items()}
    raised = None
    actual = None
    self.own = (owner, attr)
    try:
      if attr == '__init__':
        obj = owner(*args, **kwargs)
      elif free:
        actual = getattr(owner, attr)(*args, **kwargs)
      else:
        actual = getattr(self.get(rec['obj']['get']), attr)(*args, **kwargs)
    except (Stop, RecordingError):
      raise
    except ReplayNotImplemented as e:
      site = raise_site(e)
      fn = site.f_code.co_qualname
      self.fail('not_implemented', f'{fn} is not implemented', None, None, {'fn': fn},
                frame_list(site))
    except Exception as e:  # pylint: disable=broad-except
      if 'exception' not in rec:
        self.fail('unexpected_exception', f'{rec["fn"]} raised {type(e).__name__}: {e}',
                  None, rec, {'exception': type(e).__name__})
      raised = e
    finally:
      self.own = None
    if self.failure is not None:
      raise Stop()  # recorded on a thread the call started and waited for
    if self.cursor < len(self.expected):
      missing = self.expected[self.cursor]
      label = 'result' if self.cursor == self.result_call else self.cursor + 1
      self.fail('missing_call', f'{missing["fn"]} was never called', label, missing,
                None, [])
    if raised is None:
      self.check_outs(rec, args, None)
    if 'exception' in rec:
      if raised is None:
        self.fail('missing_exception', f'{rec["fn"]} returned {jsonable(actual)!r} instead '
                  'of raising', None, {'exception': rec['exception']},
                  {'result': jsonable(actual)}, [])
      self.check_exception(rec, raised, None)
    elif attr == '__init__':
      self.names[rec['ctor']['set']] = obj
    elif is_call(result_form):
      if self.implementation():
        if not same_value(self.result_value, actual) and self.result_value is not actual:
          self.fail('result_mismatch', f'{rec["fn"]} returned {jsonable(actual)!r}, not '
                    f'what {result_form["fn"]} returned', None, result_form,
                    {'result': jsonable(actual)})
      else:
        self.check_result(result_form.get('result', MISSING), actual, None)
    else:
      self.check_result(result_form, actual, None)
    for name, how in self.members:
      owner, _, member = name.partition('.')
      held = getattr(self.names[owner], member, MISSING) if owner in self.names else MISSING
      if held is MISSING:
        raise RecordingError(f'{name}: {owner} has no member {member}')
      if held is not self.names[name]:
        self.fail('member_mismatch', f'{name} is not the object {how}',
                  None, {'member': name}, None, [])
    for name, source, label in self.copies:
      owner, _, member = name.partition('.')
      held = getattr(self.get(owner), member, MISSING)
      if held is MISSING:
        raise RecordingError(f'{name}: {owner} has no member {member}')
      if held is source:
        self.fail('copy_mismatch', f'{name} is the object the call returned, not a copy of it',
                  label, {'copied': name}, None, [])
      self.confirmed += 1
    self.run_checks(rec, None, None)  # the record's own checks, on any bound name, now the call has returned
    self.verified += 1
    self.top = None

  def run(self):
    """Run every top-level record, stopping at the first failure."""
    self.python_thread_hook = threading.excepthook
    threading.excepthook = self.thread_exception
    try:
      for index, rec in enumerate(self.records):
        self.run_record(index, rec)
    except Stop:
      pass
    finally:
      threading.excepthook = self.python_thread_hook
