"""Runs the Replay proof's cases for one language and prints a summary.

Usage: python run_cases.py <python|js|cpp>

Exits 1 if any case doesn't produce its expected outcome.  Writes the full
results to results-<language>-<os>.json beside this script.
"""

import json
import os
import platform
import subprocess
import sys

import controller

HERE = os.path.dirname(os.path.abspath(__file__))

# name, side, recording, claims directory, expected fields
CASES = [
  ('A usage, FixedArray unclaimed (played back)', 'usage', 'array.jsonl',
   'claims-none', {'status': 'PASS', 'played_back': 6, 'real_calls': 0}),
  ('B usage, FixedArray claimed (verified, real)', 'usage', 'array.jsonl',
   'claims-array', {'status': 'PASS', 'played_back': 0, 'real_calls': 6}),
  ('C implementation, FixedArray claimed', 'implementation', 'array.jsonl',
   'claims-array', {'status': 'PASS', 'real_calls': 6}),
  ('D implementation, FixedArray unclaimed', 'implementation', 'array.jsonl',
   'claims-none', {'status': 'FAIL', 'reason': 'unclaimed_function',
                   'interaction': 1}),
  ('E usage, wrong recording (set(0, 4))', 'usage', 'array-wrong.jsonl',
   'claims-none', {'status': 'FAIL', 'reason': 'argument_mismatch',
                   'interaction': 2}),
]

STACK_SOURCE = {'python': 'stack.py', 'js': 'stack.mjs', 'cpp': 'stack.cpp'}

PRODUCTION = {
  'python': [['python', 'production_check.py']],
  'js': [['node', 'production_check.mjs']],
  'cpp': [['python', 'build.py', 'production'],
          ['python', 'production_check.py']],
}


def push_set_line(lang_dir, lang):
  """Line number of the PUSH-SET marker in the Stack source."""
  with open(os.path.join(lang_dir, STACK_SOURCE[lang]), encoding='utf-8') as f:
    for number, line in enumerate(f, 1):
      if 'PUSH-SET' in line:
        return number
  return None


def location_check(result, lang_dir, lang):
  """Does the first reported frame point at Stack's FixedArray.set call?"""
  frames = result.get('stack') or []
  if not frames:
    return 'missing'
  first = frames[0]
  want = push_set_line(lang_dir, lang)
  file_ok = os.path.basename(str(first.get('file', ''))) == STACK_SOURCE[lang]
  if file_ok and first.get('line') == want:
    return f'ok ({STACK_SOURCE[lang]}:{want})'
  return f'wrong ({first.get("file")}:{first.get("line")}, want ' \
         f'{STACK_SOURCE[lang]}:{want})'


def main():
  lang = sys.argv[1]
  lang_dir = os.path.join(HERE, lang)
  rows, details, all_ok = [], [], True
  for name, side, recording, claims, expect in CASES:
    result, log = controller.run_side(os.path.join(lang_dir, recording), side,
                                      os.path.join(lang_dir, claims))
    mismatches = [f'{k}={result.get(k)!r} (want {v!r})'
                  for k, v in expect.items() if result.get(k) != v]
    extra = ''
    if name.startswith('E') and not mismatches:
      extra = 'location ' + location_check(result, lang_dir, lang)
    ok = not mismatches
    all_ok &= ok
    rows.append((name, 'as expected' if ok else 'UNEXPECTED', result['status'],
                 result.get('reason', ''), extra or '; '.join(mismatches)))
    details.append({'case': name, 'ok': ok, 'result': result, 'log': log})
  prod_log, prod_ok = [], True
  for cmd in PRODUCTION[lang]:
    proc = subprocess.run(cmd, cwd=lang_dir, capture_output=True, text=True,
                          check=False)
    prod_log.append({'cmd': cmd, 'exit': proc.returncode,
                     'stdout': proc.stdout[-3000:], 'stderr': proc.stderr[-3000:]})
    if proc.returncode != 0:
      prod_ok = False
      break
  all_ok &= prod_ok
  rows.append(('F production build, no Replay code',
               'as expected' if prod_ok else 'UNEXPECTED', '', '',
               prod_log[-1]['stdout'].strip().splitlines()[-1:] and
               prod_log[-1]['stdout'].strip().splitlines()[-1] or
               prod_log[-1]['stderr'][-300:]))
  details.append({'case': 'F production', 'ok': prod_ok, 'log': prod_log})
  os_name = f'{platform.system()}-{platform.machine()}'
  print(f'== Replay proof: {lang} on {os_name}')
  for row in rows:
    print(' | '.join(str(c) for c in row))
  out = os.path.join(HERE, f'results-{lang}-{os_name}.json')
  with open(out, 'w', encoding='utf-8') as f:
    json.dump(details, f, indent=2)
  if not all_ok:
    print(json.dumps([d for d in details if not d['ok']], indent=2))
  return 0 if all_ok else 1


if __name__ == '__main__':
  sys.exit(main())
