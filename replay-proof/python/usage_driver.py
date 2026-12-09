"""Usage side: runs the real Stack against the recorded FixedArray."""

import os
import sys
import traceback

import replay_engine
import replay_hook


def scenario(stack_cls):
  """The consumer code under test; Replay checks its FixedArray calls."""
  s = stack_cls(10)
  s.push(3)
  s.push(5)
  s.peek()
  s.pop()
  s.pop()


def main():
  try:
    engine = replay_engine.Engine(os.environ['REPLAY_RECORDING'],
                                  os.environ['REPLAY_CLAIMS'])
    replay_hook.install(engine)
    from stack import Stack  # pylint: disable=import-outside-toplevel
    result = engine.run(lambda: scenario(Stack))
  except Exception:  # pylint: disable=broad-except
    result = {'status': 'ERROR', 'reason': 'harness_error',
              'message': traceback.format_exc()}
  replay_engine.write_result(result)
  return {'PASS': 0, 'FAIL': 1}.get(result['status'], 2)


if __name__ == '__main__':
  sys.exit(main())
