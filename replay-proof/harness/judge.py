"""Judges every case of the proof from the outputs its nodes left, and prints a summary per language.

Usage: python judge.py "<tags>" <outputs-dir> <runs-dir> <work-dir> <lang>...

For each case: the result its last command wrote (<outputs-dir>/<id>.result.json),
checked against how that command exited, as REPLAY.md's controller does (PASS only
with exit status 0, anything else with a nonzero one; no valid result is ERROR);
for a recording with check calls, the run without them must end the same, or the
result is FAIL check_side_effect; then the case's expected fields, resolved for the
toolchain's tags, and init's markers, in the directory the case ran in
(<runs-dir>/<id> for a C++ case built by the graph, <work-dir>/<id> for one run
through its recording's commands). Writes results-<lang>-<os>.json beside
harness/; exits 1 if any case isn't as expected.
"""

import json
import os
import platform
import sys

import cases

STATUSES = ('PASS', 'FAIL', 'INCOMPLETE', 'ERROR')


def read(path, default=''):
  try:
    with open(path, encoding='utf-8', errors='replace') as f:
      return f.read()
  except OSError:
    return default


def read_result(path):
  """The parsed result file, or None if it's missing or malformed."""
  try:
    with open(path, encoding='utf-8') as f:
      result = json.load(f)
  except (OSError, ValueError):
    return None
  return result if isinstance(result, dict) and result.get('status') in STATUSES else None


def exit_status(path):
  text = read(path, 'missing').strip()
  try:
    return int(text)
  except ValueError:
    return -1  # a crash: CMake writes a description in place of a number


def validated(prefix):
  """The result the last command wrote, checked against how it exited; and that command's log."""
  step = read(prefix + '.step', 'run').strip()
  log = {'step': step, 'exit': exit_status(prefix + '.exit'), 'stdout': read(prefix + '.stdout')[-4000:],
         'stderr': read(prefix + '.stderr')[-4000:]}
  result = read_result(prefix + '.result.json')
  if result is None:
    return {'status': 'ERROR', 'reason': 'no_valid_result',
            'message': f'{step} exited {log["exit"]} without a valid result; stderr: {log["stderr"][-800:]}'}, log
  if (result['status'] == 'PASS') != (step == 'run' and log['exit'] == 0):
    return {'status': 'ERROR', 'reason': 'inconsistent_result',
            'message': f'result {result["status"]} but {step} exited {log["exit"]}', 'reported': result}, log
  return result, log


def outcome(result):
  """What the runs with and without check calls must agree on."""
  return {k: result.get(k) for k in ('status', 'reason', 'interaction', 'call')}


def in_words(o):
  what = ' '.join(o[k] for k in ('status', 'reason') if o.get(k))
  where = ', '.join(f'{k} {o[k]}' for k in ('interaction', 'call') if o.get(k) is not None)
  return f'{what} at {where}' if where else what


def field(result, path):
  value = result
  for part in path.split('.'):
    if isinstance(value, list) and part.isdigit() and int(part) < len(value):
      value = value[int(part)]
    elif isinstance(value, dict) and part in value:
      value = value[part]
    else:
      return '<absent>'
  return value


def matches(got, want):
  if isinstance(want, dict) and 'prefix' in want:
    return isinstance(got, str) and got.startswith(want['prefix'])
  if isinstance(want, dict) and 'contains' in want:
    return isinstance(got, str) and want['contains'] in got
  return got == want


def case_result(lang, e, tags, outputs, place):
  prefix = os.path.join(outputs, e['id'])
  if not os.path.exists(prefix + '.done'):
    return {'case': e['name'], 'ok': False, 'problems': ['no output: its node did not run'], 'result': {}}
  result, log = validated(prefix)
  if (cases.has_checks(lang, e['recording']) and log['step'] == 'run' and result['status'] in ('PASS', 'FAIL')
      and 'check' not in result):
    without, _ = validated(prefix + '.nochecks')
    if outcome(without) != outcome(result):
      where = result if result['status'] != 'PASS' else without
      result = {'status': 'FAIL', 'reason': 'check_side_effect',
                'message': f'the runs with and without check calls end differently: {in_words(outcome(result))} '
                           f'with them, {in_words(outcome(without))} without them',
                'interaction': where.get('interaction'), 'with_checks': result, 'without_checks': without}
  expect, _ = cases.resolve(e, tags)
  problems = [f'{path}: expected {want!r}, got {field(result, path)!r}'
              for path, want in expect.items() if not matches(field(result, path), want)]
  markers = e.get('markers', False)
  if markers:
    teardown = markers is True and expect.get('status') == 'PASS'
    for marker, wanted in (('setup.marker', True), ('teardown.marker', teardown)):
      if os.path.exists(os.path.join(place, marker)) != wanted:
        problems.append(f'{marker} missing: init did not run' if wanted else
                        f'{marker} present: teardown ran after a FAIL or an ERROR')
  return {'case': e['name'], 'state': e['state'], 'recording': e['recording'], 'view': e['view'],
          'ok': not problems, 'problems': problems, 'result': result, 'log': [log]}


def production(e, outputs):
  prefix = os.path.join(outputs, e['id'])
  out = (read(prefix + '.stdout') + read(prefix + '.stderr')).strip()
  ok = exit_status(prefix + '.exit') == 0
  return {'case': e['name'], 'ok': ok, 'problems': [] if ok else [out[-1500:] or 'no output'], 'output': out[-1500:]}


def facts(e, tags, judged):
  """The facts calibration measured for the view of the case `of` names, as the case expects them."""
  of = next((r for r in judged if r['case'] == e['of']), {'ok': False, 'problems': ['not run'], 'result': {}})
  fp = field(of.get('result', {}), 'calibration.fingerprint')
  path = os.path.join(cases.PROOF, 'cpp', 'replay', '.calibration', f'{fp}.json')
  problems = [] if of['ok'] else [f'{e["of"]} failed: ' + '; '.join(of['problems'])]
  measured = {}
  if os.path.exists(path):
    with open(path, encoding='utf-8') as f:
      measured = json.load(f)['facts']
  else:
    problems.append(f'no facts kept for calibration {fp}')
  expect, _ = cases.resolve(e, tags)
  got = {}
  for name, want in expect.items():
    value = measured.get(name.split()[0])
    if isinstance(value, dict):
      value = value.get(name.split(' ', 1)[1])
      if name.startswith('result ') and isinstance(value, int):
        regs = measured.get('registers', [])
        value = regs[value] if 0 <= value < len(regs) else {-1: 'no pointer', -2: 'unsettled'}.get(value, value)
    got[name] = value
    if value != want:
      problems.append(f'{name}: expected {want!r}, got {value!r}')
  return {'case': e['name'], 'ok': not problems, 'problems': problems, 'facts': got, 'fingerprint': fp}


def judge(lang, tags, outputs, runs, work):
  judged = []
  for e in cases.load(lang):
    if e.get('kind') == 'production':
      judged.append(production(e, outputs))
    elif e.get('kind') == 'facts':
      judged.append(facts(e, tags, judged))
    else:
      graph = lang == 'cpp' and not e.get('own_build')
      judged.append(case_result(lang, e, tags, outputs, os.path.join(runs if graph else work, e['id'])))
  failures = 0
  for r in judged:
    status = r.get('result', {}).get('status', '')
    print(f'{"ok  " if r["ok"] else "BAD "} {r["case"]:<48} {status}')
    for p in r['problems']:
      print(f'       {p}')
    failures += not r['ok']
  name = f'results-{lang}-{platform.system().lower()}.json'
  with open(os.path.join(cases.PROOF, name), 'w', encoding='utf-8') as f:
    json.dump(judged, f, indent=2)
  print(f'{len(judged) - failures} of {len(judged)} cases as expected; details in {name}')
  return failures


def main():
  tags, outputs, runs, work = sys.argv[1].split(), sys.argv[2], sys.argv[3], sys.argv[4]
  failures = sum(judge(lang, tags, outputs, runs, work) for lang in sys.argv[5:])
  return 1 if failures else 0


if __name__ == '__main__':
  sys.exit(main())
