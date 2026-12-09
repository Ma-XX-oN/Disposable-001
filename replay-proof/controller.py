"""Replay controller for the proof (REPLAY.md "Build and run protocol").

Runs one side's optional `build` and then its `run` from the recording's
configuration record, with REPLAY_RECORDING, REPLAY_RESULT and REPLAY_CLAIMS
set, and validates the result file against the exit status.

Usage: python controller.py <recording.jsonl> <usage|implementation> <claims-dir>
"""

import json
import os
import subprocess
import sys
import tempfile

STATUSES = ('PASS', 'FAIL', 'INCOMPLETE', 'ERROR')


def read_result(path):
  """The parsed result file, or None if missing or malformed."""
  try:
    with open(path, encoding='utf-8') as f:
      result = json.load(f)
  except (OSError, ValueError):
    return None
  if not isinstance(result, dict) or result.get('status') not in STATUSES:
    return None
  return result


def run_side(recording, side, claims):
  """Run one side and return the validated result, with the command log."""
  recording = os.path.abspath(recording)
  claims = os.path.abspath(claims)
  with open(recording, encoding='utf-8') as f:
    config = json.loads(f.readline())
  commands = config[side]
  workdir = os.path.dirname(recording)
  with tempfile.TemporaryDirectory() as tmp:
    result_path = os.path.join(tmp, 'result.json')
    env = dict(os.environ, REPLAY_RECORDING=recording,
               REPLAY_RESULT=result_path, REPLAY_CLAIMS=claims)
    log = []
    for step in ('build', 'run'):
      if step not in commands:
        continue
      proc = subprocess.run(commands[step], shell=True, cwd=workdir, env=env,
                            capture_output=True, text=True, check=False)
      log.append({'step': step, 'exit': proc.returncode,
                  'stdout': proc.stdout[-3000:], 'stderr': proc.stderr[-3000:]})
      if proc.returncode != 0:
        break
      if step == 'build' and os.path.exists(result_path):
        return {'status': 'ERROR', 'reason': 'stale_build_result',
                'message': 'a successful build left a result'}, log
    result = read_result(result_path)
  last = log[-1]
  if result is None:
    return {'status': 'ERROR', 'reason': 'no_valid_result',
            'message': f'{last["step"]} exited {last["exit"]} without a valid '
                       f'result; stderr: {last["stderr"][-500:]}'}, log
  if (result['status'] == 'PASS') != (last['exit'] == 0 and last['step'] == 'run'):
    return {'status': 'ERROR', 'reason': 'inconsistent_result',
            'message': f'result {result["status"]} but {last["step"]} exited '
                       f'{last["exit"]}', 'reported': result}, log
  return result, log


def main():
  recording, side, claims = sys.argv[1:4]
  result, log = run_side(recording, side, claims)
  print(json.dumps({'result': result, 'log': log}, indent=2))
  return 0


if __name__ == '__main__':
  sys.exit(main())
