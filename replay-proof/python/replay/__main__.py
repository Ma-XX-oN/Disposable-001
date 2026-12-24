"""The Python runner: python -m replay --surface|--implementation <surface-file> [<file>...]

The fixed template for every Python test (REPLAY.md "Build and run
protocol"). Reads the recording from REPLAY_RECORDING, installs the import
hook (implementation view only), imports `init.file`, the surface's file and
any further files, for modules the surface's file doesn't import, from the
repository root (the working directory), evaluates `setup`, runs the
recording, evaluates `teardown`, and writes REPLAY_RESULT.

Exit status: 0 PASS, 1 FAIL, 2 ERROR, 3 INCOMPLETE.
"""

import argparse
import importlib.util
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


def import_file(path):
  """Import a source file of the code under test by path, unless it's already imported.

  Importing it twice would make a second copy of its classes, which the
  code's own `except` clauses and isinstance checks wouldn't match.
  """
  name = os.path.splitext(os.path.basename(path))[0]
  loaded = sys.modules.get(name)
  if loaded is not None and os.path.abspath(getattr(loaded, '__file__', None) or '') == os.path.abspath(path):
    return loaded
  spec = importlib.util.spec_from_file_location(name, path)
  module = importlib.util.module_from_spec(spec)
  sys.modules[name] = module
  spec.loader.exec_module(module)
  return module


def main(argv):
  parser = argparse.ArgumentParser(prog='python -m replay')
  view = parser.add_mutually_exclusive_group(required=True)
  view.add_argument('--surface', dest='view', action='store_const', const='surface')
  view.add_argument('--implementation', dest='view', action='store_const', const='implementation')
  parser.add_argument('surface_file')
  parser.add_argument('more_files', nargs='*', help="modules the surface's file doesn't import")
  args = parser.parse_args(argv)
  root = os.path.abspath(os.getcwd())
  try:
    engine = replay_engine.Engine(os.environ['REPLAY_RECORDING'], args.view)
  except (OSError, ValueError, replay_engine.RecordingError) as e:
    return write({'status': 'ERROR', 'reason': 'invalid_recording', 'message': str(e)})

  init = engine.config.get('init')
  ids = engine.intercepted() if engine.implementation() else set()
  if ids:
    hook.install(root, engine, ids)
  sys.path.insert(0, root)
  # init.file imported on its own, so that its errors have a reason of their own.
  try:
    init_module = import_file(os.path.join(root, init['file'])) if init else None
  except SyntaxError as e:
    return write({'status': 'INCOMPLETE', 'reason': 'init_parse_failed', 'message': str(e)})
  except Exception:  # pylint: disable=broad-except
    return write({'status': 'ERROR', 'reason': 'init_import_failed',
                  'message': traceback.format_exc()})
  try:
    for path in [args.surface_file] + args.more_files:
      hook.wrap_module(import_file(os.path.join(root, path)), engine, ids)
  except SyntaxError as e:
    return write({'status': 'INCOMPLETE', 'reason': 'parse_failed', 'message': str(e)})
  except Exception:  # pylint: disable=broad-except
    return write({'status': 'ERROR', 'reason': 'import_failed',
                  'message': traceback.format_exc()})
  try:
    engine.find_classes(root)
    engine.check_names()
  except replay_engine.RecordingError as e:
    return write({'status': 'ERROR', 'reason': 'unknown_name', 'message': str(e)})

  if init and init.get('setup'):
    try:
      eval(init['setup'], vars(init_module))  # pylint: disable=eval-used
    except Exception:  # pylint: disable=broad-except
      return write({'status': 'ERROR', 'reason': 'setup_failed',
                    'message': traceback.format_exc()})
  error = None
  try:
    engine.run()
  except replay_engine.RecordingError as e:
    error = {'status': 'ERROR', 'reason': 'invalid_recording', 'message': str(e)}
  if init and init.get('teardown'):
    try:
      eval(init['teardown'], vars(init_module))  # pylint: disable=eval-used
    except Exception:  # pylint: disable=broad-except
      error = error or {'status': 'ERROR', 'reason': 'teardown_failed',
                        'message': traceback.format_exc()}
  return write(error or engine.result())


if __name__ == '__main__':
  sys.exit(main(sys.argv[1:]))
