"""Production: runs the optimised build and checks it contains no Replay or
frida-gum code.  Run after `python build.py production`.
"""

import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
# Specific names only: plain b'frida' matches the C runtime's "Friday", and
# plain b'replay' matches the debug-info path, which contains "replay-proof".
MARKERS = (b'frida-gum', b'gum_init_embedded', b'gum_interceptor',
           b'replay_engine', b'replay::')


def main():
  exe = os.path.join(HERE, 'bin', 'production' + ('.exe' if os.name == 'nt' else ''))
  proc = subprocess.run([exe], capture_output=True, text=True, check=False)
  problems = []
  if proc.returncode != 0 or proc.stdout.split() != ['5', '5', '3']:
    problems.append(f'output {proc.stdout.strip()!r} (exit {proc.returncode}), expected "5 5 3"')
  with open(exe, 'rb') as f:
    data = f.read().lower()
  found = [m.decode() for m in MARKERS if m in data]
  if found:
    problems.append(f'binary contains {found}')
  print('OK: output 5 5 3; no Replay or frida-gum code in the binary'
        if not problems else '; '.join(problems))
  return 1 if problems else 0


if __name__ == '__main__':
  sys.exit(main())
