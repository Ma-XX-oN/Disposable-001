"""Measures MSVC's arm64 ABI where Replay's hooks depend on it.

Usage: python probe.py [arm64|x64]

Compiles ret.cpp (where a class result goes) and args.cpp (how a class is
passed by value) to assembly listings and prints each function's
instructions on one line, then builds and runs unwind.cpp (whether longjmp
runs destructors) and restore.cpp (whether RtlRestoreContext jumps back
without unwinding). Needs Visual Studio's tools for the architecture, found
by vswhere; x64 is for trying the probe on an x64 machine.
"""

import os
import re
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
SCRIPTS = {'arm64': 'vcvarsarm64.bat', 'x64': 'vcvars64.bat'}


def vcvars(arch):
  """Visual Studio's environment script for the architecture, found by vswhere."""
  vswhere = os.path.join(os.environ.get('ProgramFiles(x86)', r'C:\Program Files (x86)'), 'Microsoft Visual Studio',
                         'Installer', 'vswhere.exe')
  path = subprocess.run([vswhere, '-latest', '-products', '*', '-property', 'installationPath'],
                        capture_output=True, text=True, check=True).stdout.strip()
  return os.path.join(path, 'VC', 'Auxiliary', 'Build', SCRIPTS[arch])


def functions(asm):
  """Each function in an MSVC assembly listing: its name and its instructions on one line."""
  out, name, body = [], None, []
  for line in asm.splitlines():
    m = re.match(r'^\|?([^|\s]+)\|?\s+PROC\b(?:.*;\s*(.*))?', line)
    if m:
      name, body = (m.group(2) or m.group(1)).strip(), []
      continue
    if name is None:
      continue
    if re.search(r'\bENDP\b', line):
      out.append(f'{name}: ' + '; '.join(body))
      name = None
      continue
    text = line.split(';', 1)[0].strip()
    if (text and not text.startswith(('|', '$')) and not text.endswith(':')
        and not re.match(r'^(ALIGN|AREA|EXPORT|IMPORT|DCD|DCB|npad)\b', text)):
      body.append(re.sub(r'\s+', ' ', text))
  return out


def main():
  arch = sys.argv[1] if len(sys.argv) > 1 else 'arm64'
  work = tempfile.mkdtemp(prefix=f'msvc-{arch}-probe-')
  for f in ('ret.cpp', 'args.cpp', 'unwind.cpp', 'restore.cpp'):
    shutil.copy(os.path.join(HERE, f), work)
  bat = os.path.join(work, 'build.bat')
  with open(bat, 'w', encoding='utf-8') as f:
    f.write(f'@call "{vcvars(arch)}" >nul\n'
            '@cl /nologo /O1 /EHsc /std:c++17 /FA /c ret.cpp args.cpp || exit /b 1\n'
            '@cl /nologo /Od /EHsc /std:c++17 unwind.cpp || exit /b 1\n'
            '@cl /nologo /Od /Ob0 /EHsc /std:c++17 restore.cpp || exit /b 1\n')
  proc = subprocess.run(['cmd', '/c', bat], cwd=work, capture_output=True, text=True, check=False)
  print((proc.stdout + proc.stderr).strip())
  if proc.returncode != 0:
    return 1
  for listing in ('ret.asm', 'args.asm'):
    print(f'=== {listing}')
    with open(os.path.join(work, listing), encoding='utf-8', errors='replace') as f:
      for fn in functions(f.read()):
        print(fn)
  for exe, variant in (('unwind.exe', []), ('unwind.exe', ['zeroed']), ('restore.exe', [])):
    print(f'=== {exe}', *variant)
    run = subprocess.run([os.path.join(work, exe), *variant], capture_output=True, text=True, check=False)
    print(run.stdout.rstrip() + f'\nexit {run.returncode:#x}')
  return 0


if __name__ == '__main__':
  sys.exit(main())
