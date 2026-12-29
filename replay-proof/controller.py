"""Replay controller for the proof (REPLAY.md "Build and run protocol").

Usage: python controller.py <root> <recording.jsonl> <surface|implementation>

Runs the view's optional `build` and then its `run`, each an argument array
run without a shell, from <root> (the repository root) or from the view's
`cwd` relative to it, with REPLAY_RECORDING and REPLAY_RESULT set. Deletes
the result file before each command, so a result present after `run` was
written by `run`. Accepts PASS only when `run` exits 0 and reports PASS; any
other reported outcome needs a nonzero exit. Prints {"result", "log"} as JSON.
"""

import json
import os
import subprocess
import sys
import tempfile

STATUSES = ('PASS', 'FAIL', 'INCOMPLETE', 'ERROR')


def read_result(path):
  """The parsed result file, or None if it's missing or malformed."""
  try:
    with open(path, encoding='utf-8') as f:
      result = json.load(f)
  except (OSError, ValueError):
    return None
  if not isinstance(result, dict) or result.get('status') not in STATUSES:
    return None
  return result


def has_checks(value):
  """Whether a recording's records have a `check` anywhere."""
  if isinstance(value, dict):
    return 'check' in value or any(has_checks(v) for v in value.values())
  if isinstance(value, list):
    return any(has_checks(v) for v in value)
  return False


def validated(result, log):
  """The result a command wrote, checked against how the last command exited."""
  last = log[-1]
  if result is None:
    return {'status': 'ERROR', 'reason': 'no_valid_result',
            'message': f'{last["step"]} exited {last["exit"]} without a valid result; '
                       f'stderr: {last["stderr"][-800:]}'}
  passed = last['step'].startswith('run') and last['exit'] == 0  # `run`, or `run without checks`
  if (result['status'] == 'PASS') != passed:
    return {'status': 'ERROR', 'reason': 'inconsistent_result',
            'message': f'result {result["status"]} but {last["step"]} exited {last["exit"]}',
            'reported': result}
  return result


def outcome(result):
  """What the runs with and without check calls must agree on."""
  return {k: result.get(k) for k in ('status', 'reason', 'interaction', 'call')}


def in_words(o):
  """An outcome in words, such as `FAIL result_mismatch at interaction 3`."""
  what = ' '.join(o[k] for k in ('status', 'reason') if o.get(k))
  where = ', '.join(f'{k} {o[k]}' for k in ('interaction', 'call') if o.get(k) is not None)
  return f'{what} at {where}' if where else what


def run_view(root, recording, view, env=None):
  """Run one view; return (validated result, command log).

  When the recording has check calls and the run ends in a PASS, or in a
  FAIL that isn't one of theirs, `run` is run again with REPLAY_CHECKS=0,
  which makes Replay skip them. A check must not change what the code under
  test sees, so if the two runs end differently, the result is FAIL
  check_side_effect (REPLAY.md "Returned objects").
  """
  root = os.path.abspath(root)
  recording = os.path.abspath(recording)
  with open(recording, encoding='utf-8') as f:
    config = json.loads(f.readline())
    records = []
    for line in f:
      try:
        records.append(json.loads(line))
      except ValueError:
        pass  # a malformed line is Replay's to report, as invalid_recording
  commands = config[view]
  cwd = os.path.join(root, commands.get('cwd', '.'))
  log = []
  with tempfile.TemporaryDirectory() as tmp:
    result_path = os.path.join(tmp, 'result.json')
    run_env = dict(env or os.environ, REPLAY_RECORDING=recording, REPLAY_RESULT=result_path)

    def run(step, extra=None):
      if os.path.exists(result_path):
        os.remove(result_path)
      proc = subprocess.run(commands[step], cwd=cwd, env=dict(run_env, **(extra or {})), capture_output=True,
                            text=True, check=False)
      log.append({'step': step if not extra else f'{step} without checks', 'exit': proc.returncode,
                  'stdout': proc.stdout[-4000:], 'stderr': proc.stderr[-4000:]})
      return proc.returncode

    for step in ('build', 'run'):
      if step in commands and run(step) != 0:
        break
    result = validated(read_result(result_path), log)
    if (log[-1]['step'] == 'run' and has_checks(records) and result['status'] in ('PASS', 'FAIL')
        and 'check' not in result):
      run('run', {'REPLAY_CHECKS': '0'})
      without = validated(read_result(result_path), log)
      if outcome(without) != outcome(result):
        where = result if result['status'] != 'PASS' else without
        result = {'status': 'FAIL', 'reason': 'check_side_effect',
                  'message': f'the runs with and without check calls end differently: '
                             f'{in_words(outcome(result))} with them, {in_words(outcome(without))} without them',
                  'interaction': where.get('interaction'), 'with_checks': result, 'without_checks': without}
  return result, log


def main():
  root, recording, view = sys.argv[1:4]
  result, log = run_view(root, recording, view)
  print(json.dumps({'result': result, 'log': log}, indent=2))
  return 0


if __name__ == '__main__':
  sys.exit(main())
