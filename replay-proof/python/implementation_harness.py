"""Implementation side: drives the recording straight into the real FixedArray."""

import os
import sys
import traceback

import replay_engine


def main():
  try:
    engine = replay_engine.Engine(os.environ['REPLAY_RECORDING'],
                                  os.environ['REPLAY_CLAIMS'])
    from fixedarray import FixedArray  # pylint: disable=import-outside-toplevel
    result = engine.verify_implementation({'FixedArray': FixedArray})
  except Exception:  # pylint: disable=broad-except
    result = {'status': 'ERROR', 'reason': 'harness_error',
              'message': traceback.format_exc()}
  replay_engine.write_result(result)
  return {'PASS': 0, 'FAIL': 1}.get(result['status'], 2)


if __name__ == '__main__':
  sys.exit(main())
