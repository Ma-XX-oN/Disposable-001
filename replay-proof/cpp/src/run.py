"""Run helper for the C++ proof: python run.py <surface|implementation|production>

Runs bin/<view> (bin\\<view>.exe on Windows) from the repository root and
exits with its status.
"""

import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))


def main():
  exe = os.path.join(HERE, 'bin', sys.argv[1] + ('.exe' if os.name == 'nt' else ''))
  return subprocess.run([exe], cwd=HERE, check=False).returncode


if __name__ == '__main__':
  sys.exit(main())
