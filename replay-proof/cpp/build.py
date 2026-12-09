"""Build helper for the C++ proof: python build.py <usage|implementation|production>

Downloads the frida-gum devkit for this platform when the usage side needs it,
configures CMake once, and builds one target.  On failure it writes an
INCOMPLETE result to REPLAY_RESULT (when set) and exits 1, as REPLAY.md's build
helpers do.
"""

import json
import os
import platform
import subprocess
import sys
import tarfile
import urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
FRIDA_VERSION = '17.31.1'
BUILD_DIR = os.path.join(HERE, 'build')
CONFIG = 'RelWithDebInfo'


def devkit_name():
  """frida-gum devkit platform name for this machine."""
  system = {'Windows': 'windows', 'Linux': 'linux', 'Darwin': 'macos'}[platform.system()]
  machine = platform.machine().lower()
  arch = 'arm64' if machine in ('arm64', 'aarch64') else 'x86_64'
  return f'{system}-{arch}'


def devkit_dir():
  """Download and unpack the devkit once; return its directory."""
  name = devkit_name()
  target = os.path.join(HERE, '.devkit', name)
  header = os.path.join(target, 'frida-gum.h')
  if os.path.exists(header):
    return target
  os.makedirs(target, exist_ok=True)
  asset = f'frida-gum-devkit-{FRIDA_VERSION}-{name}.tar.xz'
  url = f'https://github.com/frida/frida/releases/download/{FRIDA_VERSION}/{asset}'
  archive = os.path.join(target, asset)
  print(f'downloading {url}', file=sys.stderr)
  urllib.request.urlretrieve(url, archive)
  with tarfile.open(archive) as tar:
    tar.extractall(target, filter='data')
  return target


def run(cmd):
  """Run a command, echoing its output; return (exit code, output)."""
  proc = subprocess.run(cmd, capture_output=True, text=True, check=False)
  sys.stderr.write(proc.stdout + proc.stderr)
  return proc.returncode, proc.stdout + proc.stderr


def incomplete(message):
  """Report a build failure as INCOMPLETE and exit 1."""
  path = os.environ.get('REPLAY_RESULT')
  if path:
    with open(path, 'w', encoding='utf-8') as f:
      json.dump({'status': 'INCOMPLETE', 'reason': 'build_failed',
                 'message': message[-2000:]}, f, indent=2)
  sys.exit(1)


def main():
  target = sys.argv[1]
  try:
    devkit = devkit_dir() if target == 'usage' else ''
  except Exception as e:  # pylint: disable=broad-except
    incomplete(f'could not get the frida-gum devkit: {e}')
  configure = ['cmake', '-S', HERE, '-B', BUILD_DIR, f'-DCMAKE_BUILD_TYPE={CONFIG}']
  if devkit:
    configure.append(f'-DFRIDA_DEVKIT={devkit}')
  code, out = run(configure)
  if code != 0:
    incomplete(out)
  code, out = run(['cmake', '--build', BUILD_DIR, '--config', CONFIG, '--target', target])
  if code != 0:
    incomplete(out)


if __name__ == '__main__':
  main()
