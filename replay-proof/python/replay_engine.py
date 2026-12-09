"""Replay's test-only engine for the proof (never shipped).

Implements the subset of REPLAY.md the proof needs: one recording per API
instance, a claims directory, playback of unclaimed functions, verification of
claimed ones, the end check, and the result file.
"""

import json
import os
import traceback

ENGINE_FILES = ('replay_engine.py', 'replay_hook.py')


class _Stop(Exception):
  """Private control flow: unwinds the consumer after the first FAIL."""


def load_recording(path):
  """Return (configuration record, interaction records) from a JSONL file."""
  with open(path, encoding='utf-8') as f:
    records = [json.loads(line) for line in f if line.strip()]
  return records[0], records[1:]


def load_claims(dir_path):
  """Return {function id: claim file} from every *.txt file in dir_path."""
  claims = {}
  for name in sorted(os.listdir(dir_path)):
    if not name.endswith('.txt'):
      continue
    with open(os.path.join(dir_path, name), encoding='utf-8') as f:
      for line in f:
        fid = line.strip()
        if not fid:
          continue
        if fid in claims:
          raise ValueError(f'{fid} is claimed in both {claims[fid]} and {name}')
        claims[fid] = name
  return claims


def caller_frames():
  """Stack frames outside Replay, innermost first."""
  frames = []
  for fs in reversed(traceback.extract_stack()):
    if os.path.basename(fs.filename) in ENGINE_FILES:
      continue
    frames.append({'file': fs.filename, 'line': fs.lineno,
                   'column': getattr(fs, 'colno', None), 'function': fs.name})
  return frames


def describe(rec):
  """Short text for an interaction record."""
  args = ', '.join(json.dumps(a) for a in rec.get('pargs', []))
  return f"{rec.get('fn')}({args})"


def write_result(result):
  """Write the result file named by REPLAY_RESULT."""
  with open(os.environ['REPLAY_RESULT'], 'w', encoding='utf-8') as f:
    json.dump(result, f, indent=2)


class Engine:
  """Playback and verification state for one recording."""

  def __init__(self, recording_path, claims_dir):
    self.config, self.interactions = load_recording(recording_path)
    self.claims = load_claims(claims_dir)
    self.cursor = 0
    self.depth = 0
    self.vars = {}
    self.real_calls = 0
    self.played_back = 0
    self.failure = None

  # -- interception (usage side) ------------------------------------------

  def wrap(self, fn):
    """Wrap one API function; called by @replay while a harness is active."""
    cls_name, fn_name = fn.__qualname__.split('.')
    engine = self

    def wrapper(obj, *args, **kwargs):
      return engine.call(cls_name, fn_name, fn, obj, args, kwargs)

    wrapper.__name__ = fn.__name__
    wrapper.__qualname__ = fn.__qualname__
    wrapper.__replay_wrapped__ = fn
    return wrapper

  def fail(self, reason, message, expected=None, actual=None, stack=True):
    """Record the first failure and unwind the consumer."""
    self.failure = {'reason': reason, 'message': message,
                    'interaction': self.cursor + 1}
    if expected is not None:
      self.failure['expected'] = expected
    if actual is not None:
      self.failure['actual'] = actual
    self.failure['stack'] = caller_frames() if stack else []
    raise _Stop()

  def call(self, cls_name, fn_name, fn, obj, args, kwargs):
    """Handle one intercepted call: play it back or verify it."""
    if self.depth > 0:  # inside claimed code: not a surface call
      return fn(obj, *args, **kwargs)
    fid = f'{cls_name}.{fn_name}'
    ctor = fn_name == '__init__'
    actual = {'fn': fn_name, 'pargs': list(args)}
    if kwargs:
      actual['nargs'] = kwargs
    if self.cursor >= len(self.interactions):
      self.fail('extra_interaction',
                f'{cls_name}.{describe(actual)} called after the recording ended',
                actual=actual)
    exp = self.interactions[self.cursor]
    e_obj = exp.get('obj')
    if ctor:
      if e_obj != cls_name or exp.get('fn') != '__init__':
        self.fail('call_mismatch',
                  f'expected {describe(exp)}, got {cls_name}.{describe(actual)}',
                  exp, actual)
    else:
      var = e_obj.get('var') if isinstance(e_obj, dict) else None
      if exp.get('fn') != fn_name or var is None or self.vars.get(var) is not obj:
        self.fail('call_mismatch',
                  f'expected {describe(exp)}, got {cls_name}.{describe(actual)}',
                  exp, actual)
    if exp.get('pargs', []) != list(args) or exp.get('nargs', {}) != kwargs:
      self.fail('argument_mismatch',
                f'{cls_name}.{exp["fn"]} expected {describe(exp)}, '
                f'got {describe(actual)}',
                {'fn': exp['fn'], 'pargs': exp.get('pargs', [])}, actual)
    raised = None
    if fid in self.claims:
      result, raised = self._run_real(fn, obj, args, kwargs, exp)
      self.real_calls += 1
      if not ctor and 'exception' not in exp and result != exp.get('result'):
        self.fail('result_mismatch',
                  f'{fid} expected {json.dumps(exp.get("result"))}, '
                  f'got {json.dumps(result)}',
                  exp, dict(actual, result=result))
    else:
      self.played_back += 1
      result = None if ctor else exp.get('result')
      if 'exception' in exp:
        raised = type(exp['exception'], (Exception,), {})()
    if ctor:
      self.vars[exp['ctor']['var']] = obj
    self.cursor += 1
    if raised is not None:
      raise raised
    return result

  def _run_real(self, fn, obj, args, kwargs, exp):
    """Run a claimed function's real body at depth 1; return (result, exception)."""
    self.depth += 1
    try:
      return fn(obj, *args, **kwargs), None
    except _Stop:
      raise
    except NotImplementedError:
      self.fail('not_implemented', f'{exp["fn"]} is claimed but unfinished', exp)
    except Exception as e:  # pylint: disable=broad-except
      if exp.get('exception') == type(e).__name__:
        return None, e
      self.fail('exception_mismatch', f'{exp["fn"]} raised {type(e).__name__}', exp)
    finally:
      self.depth -= 1

  def run(self, scenario):
    """Run the consumer scenario, then the end check; return the result."""
    try:
      scenario()
    except _Stop:
      pass
    if self.failure is None and self.cursor < len(self.interactions):
      exp = self.interactions[self.cursor]
      self.failure = {'reason': 'missing_interaction',
                      'message': f'{describe(exp)} was never called',
                      'interaction': self.cursor + 1, 'expected': exp,
                      'stack': []}
    return self.result()

  # -- implementation side -------------------------------------------------

  def verify_implementation(self, classes):
    """Drive the recording straight into the real classes."""
    owners = {}
    try:
      for exp in self.interactions:
        e_obj = exp.get('obj')
        if isinstance(e_obj, str):
          cls_name = e_obj
        else:
          cls_name = owners.get(e_obj.get('var'))
        fid = f'{cls_name}.{exp["fn"]}'
        if fid not in self.claims:
          self.fail('unclaimed_function', f'{fid} is not claimed', exp, stack=False)
        try:
          if exp['fn'] == '__init__':
            obj = classes[cls_name](*exp.get('pargs', []), **exp.get('nargs', {}))
            self.vars[exp['ctor']['var']] = obj
            owners[exp['ctor']['var']] = cls_name
            result = None
          else:
            obj = self.vars[e_obj['var']]
            result = getattr(obj, exp['fn'])(*exp.get('pargs', []),
                                             **exp.get('nargs', {}))
        except NotImplementedError:
          self.fail('not_implemented', f'{fid} is claimed but unfinished', exp,
                    stack=False)
        except Exception as e:  # pylint: disable=broad-except
          if exp.get('exception') != type(e).__name__:
            self.fail('exception_mismatch', f'{fid} raised {type(e).__name__}',
                      exp, stack=False)
          result = None
        self.real_calls += 1
        if exp['fn'] != '__init__' and 'exception' not in exp \
            and result != exp.get('result'):
          self.fail('result_mismatch',
                    f'{fid} expected {json.dumps(exp.get("result"))}, '
                    f'got {json.dumps(result)}', exp, {'result': result},
                    stack=False)
        self.cursor += 1
    except _Stop:
      pass
    return self.result()

  def result(self):
    """The result object for REPLAY_RESULT."""
    out = {'status': 'PASS' if self.failure is None else 'FAIL',
           'verified': self.cursor,
           'expected_interactions': len(self.interactions),
           'real_calls': self.real_calls, 'played_back': self.played_back}
    if self.failure is not None:
      out.update(self.failure)
    return out
