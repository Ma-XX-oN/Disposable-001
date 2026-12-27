"""Build helper for the C++ proof: python build.py <surface|implementation|production>

Generates the view's header from REPLAY_RECORDING with Replay's replay_gen.py,
configures CMake, builds the code under test on its own, then each of the
recording's imports on its own, and then the view's runner. Writes a result
to REPLAY_RESULT and exits nonzero when the build fails:

- INCOMPLETE when the code under test or one of the imports doesn't compile;
- ERROR when the recording can't be turned into a map, or the map doesn't
  compile against the code: the recording names a function or member the
  code doesn't have, or writes a value its type can't be made from.

Replay's C++ files are in REPLAY_HOME; frida-gum's devkit in FRIDA_DEVKIT, or
downloaded into Replay's .devkit/ folder.
"""

import glob
import json
import os
import platform
import subprocess
import sys
import tarfile
import urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
BUILD = os.path.join(HERE, 'build')
GENERATED = os.path.join(BUILD, 'generated')
CONFIG = 'RelWithDebInfo'
FRIDA_VERSION = '17.31.1'


def finish(status, reason, message):
  """Report a failed build in REPLAY_RESULT and exit nonzero."""
  path = os.environ.get('REPLAY_RESULT')
  if path:
    with open(path, 'w', encoding='utf-8') as f:
      json.dump({'status': status, 'reason': reason, 'message': message[-3000:]}, f, indent=2)
  sys.exit(3 if status == 'INCOMPLETE' else 2)


def devkit():
  """frida-gum's devkit for this machine: FRIDA_DEVKIT, or downloaded once."""
  if os.environ.get('FRIDA_DEVKIT'):
    return os.environ['FRIDA_DEVKIT']
  system = {'Windows': 'windows', 'Linux': 'linux', 'Darwin': 'macos'}[platform.system()]
  arch = 'arm64' if platform.machine().lower() in ('arm64', 'aarch64') else 'x86_64'
  name = f'{system}-{arch}'
  target = os.path.join(os.environ['REPLAY_HOME'], '.devkit', name)
  if not os.path.exists(os.path.join(target, 'frida-gum.h')):
    os.makedirs(target, exist_ok=True)
    asset = f'frida-gum-devkit-{FRIDA_VERSION}-{name}.tar.xz'
    archive = os.path.join(target, asset)
    urllib.request.urlretrieve(
        f'https://github.com/frida/frida/releases/download/{FRIDA_VERSION}/{asset}', archive)
    with tarfile.open(archive) as tar:
      tar.extractall(target, filter='data')
  return target


def run(cmd):
  proc = subprocess.run(cmd, capture_output=True, text=True, check=False)
  sys.stderr.write(proc.stdout + proc.stderr)
  return proc.returncode, proc.stdout + proc.stderr


def main():
  view = sys.argv[1]
  home = os.environ['REPLAY_HOME']
  os.makedirs(GENERATED, exist_ok=True)
  imports = []
  if view != 'production':
    code, out = run([sys.executable, os.path.join(home, 'replay_gen.py'), os.environ['REPLAY_RECORDING'], view,
                     os.path.join(GENERATED, f'replay_generated_{view}.h')])
    if code != 0:
      finish('ERROR', 'invalid_recording', out)
    with open(os.environ['REPLAY_RECORDING'], encoding='utf-8') as f:
      imports = json.loads(f.readline()).get('imports', [])
  # Each import compiled on its own, so that its errors are INCOMPLETE too.
  for old in glob.glob(os.path.join(GENERATED, 'import_check_*.cpp')):
    os.remove(old)
  for k, line in enumerate(imports or ['// no imports']):
    with open(os.path.join(GENERATED, f'import_check_{k}.cpp'), 'w', encoding='utf-8') as f:
      f.write(line + '\n')
  try:
    kit = devkit() if view == 'implementation' else ''
  except Exception as e:  # pylint: disable=broad-except
    finish('ERROR', 'no_devkit', f'could not get the frida-gum devkit: {e}')
  configure = ['cmake', '-S', HERE, '-B', BUILD, f'-DCMAKE_BUILD_TYPE={CONFIG}', f'-DREPLAY_HOME={home}',
               f'-DGENERATED_DIR={GENERATED}']
  if kit:
    configure.append(f'-DFRIDA_DEVKIT={kit}')
  code, out = run(configure)
  if code != 0:
    finish('ERROR', 'configure_failed', out)
  build = ['cmake', '--build', BUILD, '--config', CONFIG, '--target']
  if view == 'production':
    code, out = run(build + ['production'])
    sys.exit(0 if code == 0 else 3)
  code, out = run(build + [f'code_{view}'])
  if code != 0:
    finish('INCOMPLETE', 'build_failed', out)
  code, out = run(build + [f'imports_{view}'])
  if code != 0:
    finish('INCOMPLETE', 'import_build_failed', out)
  code, out = run(build + [view])
  if code != 0:
    finish('ERROR', 'map_build_failed', 'the map generated from the recording does not compile against the code: '
           'the recording names a function or member the code does not have, or writes a value its type '
           'cannot be made from.\n' + out)


if __name__ == '__main__':
  main()
