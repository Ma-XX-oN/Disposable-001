"""Replay's Python engine for the proof (REPLAY.md).

Runs one recording in one view:

- surface: the harness makes each top-level call on the real API under test
  and checks its result; `calls` are ignored, except that a result written as
  a call stands for that call's result.
- implementation: the import hook (hook.py) also routes every call into a
  function named in `calls` or a result written as a call to intercept(),
  which checks its receiver, arguments and order, calls the real function,
  and plays the call back when it raises the not-implemented signal.

The first failure ends the run.  The result follows REPLAY.md's result
protocol; `played_back` and `real_calls` are extra diagnostics.
"""

import json
import os
import sys

from replay import NotImplemented as ReplayNotImplemented

ENGINE_DIR = os.path.dirname(os.path.abspath(__file__))
MISSING = object()


class Stop(BaseException):
  """Unwinds the code under test after the first failure.

  A BaseException, so the code under test's own `except Exception` can't
  catch it.
  """


class RecordingError(Exception):
  """The recording is invalid, or names something the code doesn't have: ERROR."""


def load_recording(path):
  """Return (configuration record, top-level records) from a JSONL file."""
  records = []
  with open(path, encoding='utf-8') as f:
    for number, line in enumerate(f, 1):
      if line.strip():
        try:
          records.append(json.loads(line))
        except json.JSONDecodeError as e:
          raise RecordingError(f'recording line {number}, column {e.colno}: {e.msg}') from e
  if not records:
    raise RecordingError('the recording is empty')
  return records[0], records[1:]


def is_call(form):
  """Whether a result form is a result written as a call."""
  return isinstance(form, dict) and 'fn' in form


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


def jsonable(value):
  """A value as it can appear in a result file."""
  try:
    json.dumps(value)
    return value
  except TypeError:
    return f'<{type(value).__name__} at {id(value):#x}>'


def frame_list(frame):
  """Frames outside Replay, innermost first, from a frame object."""
  frames = []
  while frame is not None:
    path = os.path.abspath(frame.f_code.co_filename)
    if not path.startswith(ENGINE_DIR):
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
    self.view = view
    self.names = {}           # plain and dotted names -> bound object or value
    self.failure = None
    self.verified = 0
    self.played_back = 0
    self.real_calls = 0
    self.depth = 0            # > 0 while an intercepted function's own code runs
    self.top = None           # index of the running top-level record
    self.expected = []        # its calls, then a result written as a call
    self.cursor = 0           # next entry of self.expected
    self.result_call = None   # index in self.expected of the result written as a call
    self.result_value = MISSING
    self.members = []         # dotted names a constructor bound in this record
    self.classes = {}         # class name -> class, from the code under test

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

  def find_classes(self, root):
    """Classes defined in the code under test's loaded modules."""
    for module in list(sys.modules.values()):
      path = getattr(module, '__file__', None)
      if not path or not os.path.abspath(path).startswith(root):
        continue
      for value in vars(module).values():
        if isinstance(value, type) and value.__module__ == module.__name__:
          self.classes.setdefault(value.__qualname__, value)

  def resolve(self, fid):
    """(class, attribute) for an identifier such as Stack.push; ERROR if unknown."""
    cls_name, _, attr = fid.rpartition('.')
    cls = self.classes.get(cls_name)
    if cls is None or attr not in vars(cls):
      raise RecordingError(f'{fid} is not a function in the code under test')
    return cls, attr

  def check_names(self):
    """Every function a record names must exist: ERROR otherwise."""
    for rec in self.records:
      self.resolve(rec['fn'])
      for entry in rec.get('calls', []):
        self.resolve(entry['fn'])
      if is_call(rec.get('result')):
        self.resolve(rec['result']['fn'])

  # -- failures and results -----------------------------------------------------

  def fail(self, reason, message, call=None, expected=None, actual=None, frames=None):
    """Record the first failure and unwind the code under test."""
    failure = {'reason': reason, 'message': message}
    if self.top is not None:
      failure['interaction'] = self.top + 1
    if call is not None:
      failure['call'] = call
    if expected is not None:
      failure['expected'] = expected
    if actual is not None:
      failure['actual'] = actual
    failure['stack'] = frames if frames is not None else frame_list(sys._getframe(1))
    self.failure = failure
    raise Stop()

  def result(self):
    out = {'status': 'PASS' if self.failure is None else 'FAIL',
           'verified': self.verified,
           'expected_interactions': self.expected_interactions(),
           'played_back': self.played_back, 'real_calls': self.real_calls}
    if self.failure is not None:
      out.update(self.failure)
    return out

  # -- names and values ---------------------------------------------------------

  def get(self, name):
    if name not in self.names:
      raise RecordingError(f'{name} is used before it is bound')
    return self.names[name]

  def argument(self, form):
    """The value the harness passes for an in argument."""
    if isinstance(form, dict) and 'get' in form:
      return self.get(form['get'])
    return form

  def matches(self, form, actual):
    """Whether an actual argument matches an in-argument form."""
    if isinstance(form, dict) and 'get' in form:
      want = self.get(form['get'])
      return want is actual if not isinstance(want, (int, float, str, bool, type(None))) \
          else same_value(want, actual)
    return same_value(form, actual)

  def check_result(self, form, actual, call):
    """Check a returned value against a result form, binding any `set` name."""
    if form is MISSING:
      return
    if isinstance(form, dict) and 'get' in form:
      if not self.matches(form, actual):
        self.fail('result_mismatch', f'expected the value bound to {form["get"]}, '
                  f'got {jsonable(actual)!r}', call, form, {'result': jsonable(actual)})
      return
    if isinstance(form, dict) and 'set' in form:
      if 'expected' in form and not same_value(form['expected'], actual):
        self.fail('result_mismatch', f'expected {form["expected"]!r}, got '
                  f'{jsonable(actual)!r}', call, form, {'result': jsonable(actual)})
      self.names[form['set']] = actual
      return
    if not same_value(form, actual):
      self.fail('result_mismatch', f'expected {form!r}, got {jsonable(actual)!r}',
                call, form, {'result': jsonable(actual)})

  def played_back_value(self, form):
    """What a played-back call returns for its result form."""
    if form is MISSING:
      return None
    if isinstance(form, dict) and 'get' in form:
      return self.get(form['get'])
    if isinstance(form, dict) and 'set' in form:
      value = form.get('expected')
      self.names[form['set']] = value
      return value
    return form

  # -- the implementation view's interception -----------------------------------

  def intercept(self, fid, original, obj, args, kwargs):
    """One call into a function the recording names in `calls`."""
    if self.depth > 0 or self.top is None:
      return original(obj, *args, **kwargs)   # an API's inside, or init's calls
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
    if not ctor and not self.matches(exp.get('obj', {}), obj):
      self.fail('receiver_mismatch', f'{fid} was called on another object', label,
                exp, actual)
    want = exp.get('pargs', [])
    if len(want) != len(args) or not all(self.matches(w, a) for w, a in zip(want, args)) \
        or exp.get('nargs', {}) != kwargs:
      self.fail('argument_mismatch', f'{fid} expected {want}, got {actual["pargs"]}',
                label, {'fn': exp['fn'], 'pargs': want}, actual)
    self.cursor += 1
    self.depth += 1
    try:
      result = original(obj, *args, **kwargs)
    except ReplayNotImplemented:
      self.depth -= 1
      if ctor:
        self.fail('not_implemented', f'constructor {fid} raised the not-implemented '
                  'signal', label, exp, actual)
      self.played_back += 1
      self.verified += 1
      value = self.played_back_value(exp.get('result', MISSING))
      if index == self.result_call:
        self.result_value = value
      return value
    except Stop:
      self.depth -= 1
      raise
    except Exception as e:  # pylint: disable=broad-except
      self.depth -= 1
      self.fail('unexpected_exception', f'{fid} raised {type(e).__name__}: {e}', label,
                exp, dict(actual, exception=type(e).__name__))
    self.depth -= 1
    self.real_calls += 1
    if ctor:
      self.names[exp['ctor']['set']] = obj
      if '.' in exp['ctor']['set']:
        self.members.append(exp['ctor']['set'])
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
    cls, attr = self.resolve(rec['fn'])
    args = [self.argument(a) for a in rec.get('pargs', [])]
    kwargs = {k: self.argument(v) for k, v in rec.get('nargs', {}).items()}
    try:
      if attr == '__init__':
        obj = cls(*args, **kwargs)
        actual = None
      else:
        actual = getattr(self.get(rec['obj']['get']), attr)(*args, **kwargs)
    except Stop:
      raise
    except ReplayNotImplemented as e:
      site = raise_site(e)
      fn = site.f_code.co_qualname
      self.fail('not_implemented', f'{fn} is not implemented', None, None, {'fn': fn},
                frame_list(site))
    except Exception as e:  # pylint: disable=broad-except
      self.fail('unexpected_exception', f'{rec["fn"]} raised {type(e).__name__}: {e}',
                None, rec, {'exception': type(e).__name__})
    if self.cursor < len(self.expected):
      missing = self.expected[self.cursor]
      label = 'result' if self.cursor == self.result_call else self.cursor + 1
      self.fail('missing_call', f'{missing["fn"]} was never called', label, missing,
                None, [])
    if attr == '__init__':
      self.names[rec['ctor']['set']] = obj
    if is_call(result_form):
      if self.implementation():
        if not same_value(self.result_value, actual) and self.result_value is not actual:
          self.fail('result_mismatch', f'{rec["fn"]} returned {jsonable(actual)!r}, not '
                    f'what {result_form["fn"]} returned', None, result_form,
                    {'result': jsonable(actual)})
      else:
        self.check_result(result_form.get('result', MISSING), actual, None)
    else:
      self.check_result(result_form, actual, None)
    for name in self.members:
      owner, _, member = name.partition('.')
      held = getattr(self.get(owner), member, MISSING)
      if held is MISSING:
        raise RecordingError(f'{name}: {owner} has no member {member}')
      if held is not self.names[name]:
        self.fail('member_mismatch', f'{name} is not the object its constructor built',
                  None, {'member': name}, None, [])
    self.verified += 1
    self.top = None

  def run(self):
    """Run every top-level record, stopping at the first failure."""
    try:
      for index, rec in enumerate(self.records):
        self.run_record(index, rec)
    except Stop:
      pass
