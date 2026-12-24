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


def run_view(root, recording, view, env=None):
  """Run one view; return (validated result, command log)."""
  root = os.path.abspath(root)
  recording = os.path.abspath(recording)
  with open(recording, encoding='utf-8') as f:
    config = json.loads(f.readline())
  commands = config[view]
  cwd = os.path.join(root, commands.get('cwd', '.'))
  log = []
  with tempfile.TemporaryDirectory() as tmp:
    result_path = os.path.join(tmp, 'result.json')
    run_env = dict(env or os.environ, REPLAY_RECORDING=recording, REPLAY_RESULT=result_path)
    for step in ('build', 'run'):
      if step not in commands:
        continue
      if os.path.exists(result_path):
        os.remove(result_path)
      proc = subprocess.run(commands[step], cwd=cwd, env=run_env, capture_output=True,
                            text=True, check=False)
      log.append({'step': step, 'exit': proc.returncode,
                  'stdout': proc.stdout[-4000:], 'stderr': proc.stderr[-4000:]})
      if proc.returncode != 0:
        break
    result = read_result(result_path)
  last = log[-1]
  if result is None:
    return {'status': 'ERROR', 'reason': 'no_valid_result',
            'message': f'{last["step"]} exited {last["exit"]} without a valid result; '
                       f'stderr: {last["stderr"][-800:]}'}, log
  passed = last['step'] == 'run' and last['exit'] == 0
  if (result['status'] == 'PASS') != passed:
    return {'status': 'ERROR', 'reason': 'inconsistent_result',
            'message': f'result {result["status"]} but {last["step"]} exited {last["exit"]}',
            'reported': result}, log
  return result, log


def main():
  root, recording, view = sys.argv[1:4]
  result, log = run_view(root, recording, view)
  print(json.dumps({'result': result, 'log': log}, indent=2))
  return 0


if __name__ == '__main__':
  sys.exit(main())
