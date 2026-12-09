"""Production: the same Stack and FixedArray, with no Replay engine installed."""

import sys

from fixedarray import FixedArray
from stack import Stack


def main():
  problems = []
  s = Stack(10)
  s.push(3)
  s.push(5)
  results = [s.peek(), s.pop(), s.pop()]
  if results != [5, 5, 3]:
    problems.append(f'results {results}, expected [5, 5, 3]')
  for name in ('__init__', 'set', 'get'):
    fn = getattr(FixedArray, name)
    if hasattr(fn, '__replay_wrapped__'):
      problems.append(f'FixedArray.{name} is wrapped')
    if not fn.__code__.co_filename.endswith('fixedarray.py'):
      problems.append(f'FixedArray.{name} is not the original function')
  if 'replay_engine' in sys.modules:
    problems.append('replay_engine was imported')
  print('OK: results [5, 5, 3]; FixedArray functions are the originals; '
        'no engine loaded' if not problems else '; '.join(problems))
  return 1 if problems else 0


if __name__ == '__main__':
  sys.exit(main())
