"""The Python runner: python -m replay --surface|--implementation

The fixed template for every Python test (REPLAY.md "Build and run
protocol"). Reads the recording from REPLAY_RECORDING, installs the import
hook (implementation view only), runs the recording's `imports` in a namespace
of its own, from the repository root (the working directory), evaluates
`setup` there, runs the recording, evaluates `teardown` if the run passed,
and writes REPLAY_RESULT. The recording's names resolve in that namespace, as
code written after its imports would see them.

Exit status: 0 PASS, 1 FAIL, 2 ERROR, 3 INCOMPLETE.
"""

import argparse
import ast
import json
import os
import sys
import traceback

from replay import engine as replay_engine
from replay import hook

EXIT = {'PASS': 0, 'FAIL': 1, 'ERROR': 2, 'INCOMPLETE': 3}


def write(result):
  with open(os.environ['REPLAY_RESULT'], 'w', encoding='utf-8') as f:
    json.dump(result, f, indent=2)
  return EXIT[result['status']]


def single_import(entry):
  """Whether an `imports` entry is one import statement and nothing else."""
  if not isinstance(entry, str):
    return False
  try:
    tree = ast.parse(entry)
  except SyntaxError:
    return False
  return len(tree.body) == 1 and isinstance(tree.body[0], (ast.Import, ast.ImportFrom))


def main(argv):
  parser = argparse.ArgumentParser(prog='python -m replay')
  view = parser.add_mutually_exclusive_group(required=True)
  view.add_argument('--surface', dest='view', action='store_const', const='surface')
  view.add_argument('--implementation', dest='view', action='store_const', const='implementation')
  args = parser.parse_args(argv)
  root = os.path.abspath(os.getcwd())
  try:
    engine = replay_engine.Engine(os.environ['REPLAY_RECORDING'], args.view)
  except (OSError, ValueError, replay_engine.RecordingError) as e:
    return write({'status': 'ERROR', 'reason': 'invalid_recording', 'message': str(e)})

  imports = engine.config.get('imports', [])
  for entry in imports:
    if not single_import(entry):
      return write({'status': 'ERROR', 'reason': 'invalid_recording',
                    'message': f'imports: {entry!r} is not a single import statement'})
  init = engine.config.get('init', {})
  ids = engine.intercepted() if engine.implementation() else set()
  if ids:
    hook.install(root, engine, ids)
  sys.path.insert(0, root)
  namespace = {'__name__': '__replay__'}
  for entry in imports:
    try:
      exec(entry, namespace)  # pylint: disable=exec-used
    except SyntaxError as e:
      return write({'status': 'INCOMPLETE', 'reason': 'parse_failed', 'message': f'{entry}: {e}'})
    except Exception:  # pylint: disable=broad-except
      return write({'status': 'ERROR', 'reason': 'import_failed',
                    'message': f'{entry}:\n{traceback.format_exc()}'})
  engine.namespace = namespace
  try:
    engine.check_names()
    engine.wrap(ids)
  except replay_engine.RecordingError as e:
    return write({'status': 'ERROR', 'reason': 'unknown_name', 'message': str(e)})

  if init.get('setup'):
    try:
      eval(init['setup'], namespace)  # pylint: disable=eval-used
    except Exception:  # pylint: disable=broad-except
      return write({'status': 'ERROR', 'reason': 'setup_failed',
                    'message': traceback.format_exc()})
  try:
    engine.run()
  except replay_engine.RecordingError as e:  # an ERROR: no teardown (REPLAY.md, `init`)
    return write({'status': 'ERROR', 'reason': 'invalid_recording', 'message': str(e)})
  if init.get('teardown') and engine.failure is None:  # nor after a FAIL: only after a PASS
    try:
      eval(init['teardown'], namespace)  # pylint: disable=eval-used
    except Exception:  # pylint: disable=broad-except
      return write({'status': 'ERROR', 'reason': 'teardown_failed', 'message': traceback.format_exc()})
  return write(engine.result())


if __name__ == '__main__':
  sys.exit(main(sys.argv[1:]))
