"""Measures MSVC's arm64 ABI where Replay's hooks depend on it.

Usage: python probe.py [arm64|x64]

Compiles ret.cpp (where a class result goes) and args.cpp (how a class is
passed by value) to assembly listings and prints each function's
instructions on one line, then builds and runs unwind.cpp (whether longjmp
runs destructors), restore.cpp (whether RtlRestoreContext jumps back
without unwinding) and record.cpp (whether it jumps back to a setjmp, given a
STATUS_LONGJUMP record, unoptimised and optimised, and which registers the
record supplies). Then it disassembles longjmp from the static vcruntime
of each architecture Visual Studio has libraries for, to show when it calls
RtlUnwind. Last it builds harden.cpp with Control Flow Guard, CET shadow
stack compatibility (x64) and EH continuation metadata, and runs each jump
back there (`python probe.py <arch> harden` runs only that). Needs Visual
Studio's tools for the architecture, found by vswhere; x64 is for trying the
probe on an x64 machine.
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


def disassembled(text, pattern=re.compile(r'longjmp|jump_buffer', re.I)):
  """The blocks of a dumpbin /disasm listing whose label matches: a label line to the next blank line.

  Only a label after a blank line starts a block; labels inside a function (LJ10:) don't.
  """
  out, keep, after_blank = [], False, True
  for line in text.splitlines():
    m = re.match(r'^(\S+):$', line)
    if m and after_blank:
      keep = bool(pattern.search(m.group(1)))
    elif not line.strip():
      if keep:
        out.append('')
      keep = False
    if keep:
      out.append(line)
    after_blank = not line.strip()
  return out


def longjmp_listings(arch, work):
  """Disassembles longjmp from the static vcruntime of every architecture installed, printing it."""
  bat = os.path.join(work, 'disasm.bat')
  with open(bat, 'w', encoding='utf-8') as f:
    f.write(f'@call "{vcvars(arch)}" >nul\n'
            '@echo VCToolsVersion=%VCToolsVersion%\n'
            '@for %%a in (arm64 x64) do @if exist "%VCToolsInstallDir%lib\\%%a\\libvcruntime.lib" '
            'dumpbin /nologo /disasm "%VCToolsInstallDir%lib\\%%a\\libvcruntime.lib" > vcruntime-%%a.txt\n')
  proc = subprocess.run(['cmd', '/c', bat], cwd=work, capture_output=True, text=True, check=False)
  print((proc.stdout + proc.stderr).strip())
  for lib in ('arm64', 'x64'):
    path = os.path.join(work, f'vcruntime-{lib}.txt')
    if not os.path.exists(path):
      print(f'=== longjmp in {lib} libvcruntime.lib: no library')
      continue
    print(f'=== longjmp in {lib} libvcruntime.lib')
    with open(path, encoding='utf-8', errors='replace') as f:
      print('\n'.join(disassembled(f.read())))


# harden.cpp's builds: the compiler's and the linker's switches for each protection. /CETCOMPAT is x64's only.
HARDENED = [
  ('plain', '', ''),
  ('cfg', '/guard:cf', '/guard:cf'),
  ('ehcont', '/guard:cf /guard:ehcont', '/guard:cf /guard:ehcont'),
  ('cet', '', '/CETCOMPAT'),
  ('all', '/guard:cf /guard:ehcont', '/guard:cf /guard:ehcont /CETCOMPAT'),
]


def hardened(arch, work):
  """harden.cpp built with each protection, and each of its jumps run in a process of its own."""
  shutil.copy(os.path.join(HERE, 'harden.cpp'), work)
  for name, cl_flags, link_flags in HARDENED:
    if 'CETCOMPAT' in link_flags and arch != 'x64':
      print(f'=== harden-{name}: /CETCOMPAT is for x64 only')
      continue
    bat = os.path.join(work, f'harden-{name}.bat')
    with open(bat, 'w', encoding='utf-8') as f:
      f.write(f'@call "{vcvars(arch)}" >nul\n'
              f'@cl /nologo /Od /Ob0 /EHsc /std:c++17 {cl_flags} /Fe:harden-{name}.exe harden.cpp /link {link_flags}\n')
    proc = subprocess.run(['cmd', '/c', bat], cwd=work, capture_output=True, text=True, check=False)
    if proc.returncode != 0:
      print(f'=== harden-{name}: build failed\n{(proc.stdout + proc.stderr).strip()[-1500:]}')
      continue
    for how in ('restore', 'longjmp', 'zeroed'):
      print(f'=== harden-{name} ({cl_flags or "-"}; link {link_flags or "-"}) {how}')
      run = subprocess.run([os.path.join(work, f'harden-{name}.exe'), how], capture_output=True, text=True,
                           check=False)
      print(run.stdout.rstrip() + f'\nexit {run.returncode:#x}')


def main():
  arch = sys.argv[1] if len(sys.argv) > 1 else 'arm64'
  work = tempfile.mkdtemp(prefix=f'msvc-{arch}-probe-')
  if sys.argv[2:] == ['harden']:  # only the protections
    hardened(arch, work)
    return 0
  for f in ('ret.cpp', 'args.cpp', 'unwind.cpp', 'restore.cpp', 'record.cpp'):
    shutil.copy(os.path.join(HERE, f), work)
  bat = os.path.join(work, 'build.bat')
  with open(bat, 'w', encoding='utf-8') as f:
    f.write(f'@call "{vcvars(arch)}" >nul\n'
            '@cl /nologo /O1 /EHsc /std:c++17 /FA /c ret.cpp args.cpp || exit /b 1\n'
            '@cl /nologo /Od /EHsc /std:c++17 unwind.cpp || exit /b 1\n'
            '@cl /nologo /Od /Ob0 /EHsc /std:c++17 restore.cpp || exit /b 1\n'
            '@cl /nologo /Od /Ob0 /EHsc /std:c++17 record.cpp || exit /b 1\n'
            '@cl /nologo /O2 /EHsc /std:c++17 /Fe:record-o2.exe record.cpp || exit /b 1\n')
  proc = subprocess.run(['cmd', '/c', bat], cwd=work, capture_output=True, text=True, check=False)
  print((proc.stdout + proc.stderr).strip())
  if proc.returncode != 0:
    return 1
  for listing in ('ret.asm', 'args.asm'):
    print(f'=== {listing}')
    with open(os.path.join(work, listing), encoding='utf-8', errors='replace') as f:
      for fn in functions(f.read()):
        print(fn)
  runs = [('unwind.exe', []), ('unwind.exe', ['zeroed']), ('restore.exe', [])]
  runs += [(exe, [how]) for exe in ('record.exe', 'record-o2.exe') for how in ('os', 'set')]
  for exe, variant in runs:
    print(f'=== {exe}', *variant)
    run = subprocess.run([os.path.join(work, exe), *variant], capture_output=True, text=True, check=False)
    print(run.stdout.rstrip() + f'\nexit {run.returncode:#x}')
  longjmp_listings(arch, work)
  hardened(arch, work)
  return 0


if __name__ == '__main__':
  sys.exit(main())
