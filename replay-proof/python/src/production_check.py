"""Production: the code under test, run without Replay installed.

Exits 0 when the Stack works, Replay isn't importable, and the functions are
the originals.
"""

import importlib.util
import sys

from stack import Stack


def main():
  problems = []
  s = Stack(10)
  s.push(3)
  s.push(5)
  results = [s.pop(), s.pop()]
  if results != [5, 3]:
    problems.append(f'results {results}, expected [5, 3]')
  if importlib.util.find_spec('replay') is not None:
    problems.append('Replay is importable here')
  if any(name == 'replay' or name.startswith('replay.') for name in sys.modules):
    problems.append('a Replay module was loaded')
  for cls in (Stack, type(s.a)):
    for name, fn in vars(cls).items():
      if hasattr(fn, '__replay_original__'):
        problems.append(f'{cls.__name__}.{name} is wrapped')
  print('OK: results [5, 3]; Replay neither importable nor loaded; functions are '
        'the originals' if not problems else '; '.join(problems))
  return 1 if problems else 0


if __name__ == '__main__':
  sys.exit(main())
