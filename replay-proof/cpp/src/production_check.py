"""Production: builds the optimised program and checks it works and contains no
Replay or frida-gum code.
"""

import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
# Specific names only: plain b'frida' matches the C runtime's "Friday", and
# plain b'replay' matches paths in the debug information.
MARKERS = (b'frida-gum', b'gum_init_embedded', b'gum_interceptor', b'replay_handler',
           b'replay_not_implemented', b'replay::')


def main():
  build = subprocess.run([sys.executable, os.path.join(HERE, 'build.py'), 'production', 'stack.h'],
                         capture_output=True, text=True, check=False)
  if build.returncode != 0:
    print(f'production build failed:\n{build.stdout}{build.stderr}'[-3000:])
    return 1
  exe = os.path.join(HERE, 'bin', 'production' + ('.exe' if os.name == 'nt' else ''))
  proc = subprocess.run([exe], capture_output=True, text=True, check=False)
  problems = []
  if proc.returncode != 0 or proc.stdout.split() != ['5', '3']:
    problems.append(f'output {proc.stdout.strip()!r} (exit {proc.returncode}), expected "5 3"')
  with open(exe, 'rb') as f:
    data = f.read().lower()
  found = [m.decode() for m in MARKERS if m in data]
  if found:
    problems.append(f'the binary contains {found}')
  print('OK: output 5 3; no Replay or frida-gum code in the binary' if not problems else '; '.join(problems))
  return 1 if problems else 0


if __name__ == '__main__':
  sys.exit(main())
