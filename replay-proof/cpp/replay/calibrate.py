"""Replay's calibration (REPLAY.md "C++ objects and constructors", Calibration).

Usage: python calibrate.py <view> <toolchain-file> <bin-dir> <generated-dir> -- <build command...>

Writes <generated-dir>/replay_calibration_<view>.h, the facts a view is
compiled with, measured for the toolchain <toolchain-file> describes
(KEY=VALUE lines its build writes: compiler, version, target, flags and
frida-gum version). The facts are kept under REPLAY_HOME/.calibration/, keyed
by a fingerprint of the toolchain, the view and Replay's C++ sources. When
none are kept for the fingerprint, it builds the view's calibration program
(target calibrate_<view>, which the build command, given a target's name
last, builds into <bin-dir>), runs each of its probe groups in a process of
its own, and, for the implementation view, runs Replay's self-check: the
recording selfcheck/selfcheck.jsonl, on Replay's own probe classes, in that
view (target selfcheck_implementation), with the facts just measured. It
saves what it found, and reports any fact that differs from the last
calibration of the same compiler and target, as after a compiler update.

Exits 1, explaining on stderr, when a fact Replay needs doesn't hold and has
no fallback, or the self-check doesn't pass; the view's build then reports
ERROR platform_check_failed. The jumps back to a setjmp for the
not-implemented signal it tries are, in order, REPLAY_CALIBRATION_JUMPS
(comma-separated), or by default `restore` (RtlRestoreContext with a
STATUS_LONGJUMP record), then `longjmp`, on Windows, and `longjmp` elsewhere.
"""

import datetime
import glob
import hashlib
import json
import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
# Every source of Replay's C++ harness: the self-check's result holds for the engine it ran.
SOURCES = ('calibrate.cpp', 'calibrate.py', 'engine.cpp', 'intercept.cpp', 'json.h', 'replay_abi.hpp',
           'replay_detail.hpp', 'replay_gen.py', 'replay_gum.hpp', 'replay_internal.h', 'replay_jump.cpp',
           'replay_jump.hpp', 'Replay.hpp', 'runner.cpp', 'symbols.cpp', 'selfcheck/selfcheck.h',
           'selfcheck/selfcheck.cpp', 'selfcheck/selfcheck.jsonl')
EXE = '.exe' if os.name == 'nt' else ''
KEYS = 32    # replay_abi.hpp kKeys
SIZES = 73   # replay_abi.hpp kSizes: 1 to 72 bytes, then larger
NO_POINTER, UNSETTLED = -1, -2  # replay_abi.hpp
GROUP_TIMEOUT = 600


def size_index(n):
  return n - 1 if n <= 72 else 72


def read_toolchain(path):
  """The toolchain file's KEY=VALUE lines."""
  out = {}
  with open(path, encoding='utf-8') as f:
    for line in f:
      key, sep, value = line.rstrip('\n').partition('=')
      if sep:
        out[key.strip()] = value.strip()
  return out


def describe(toolchain):
  """The toolchain in words, for reports and results."""
  return (f'{toolchain.get("compiler", "?")} {toolchain.get("version", "?")} ({toolchain.get("target", "?")}), '
          f'flags {" ".join(toolchain.get("flags", "").split())}, frida-gum {toolchain.get("frida") or "none"}')


def jump_candidates():
  wanted = os.environ.get('REPLAY_CALIBRATION_JUMPS')
  if wanted:
    return [w.strip() for w in wanted.split(',') if w.strip()]
  return ['restore', 'longjmp'] if os.name == 'nt' else ['longjmp']


def fakes():
  """Proof only: the faked facts asked for, which a calibration is kept apart by."""
  return ' | '.join(os.environ.get(k, '') for k in ('REPLAY_CALIBRATION_FAKE', 'REPLAY_CALIBRATION_FAKE_PROBE')
                    if os.environ.get(k)) or ''


def fake(facts):
  """Proof only: REPLAY_CALIBRATION_FAKE="result <member|free> <key> <size index>=<register>" or
  "by_address <key> <size index>=<0|1>" overrides a measured fact before the self-check runs, to show the checks
  catch a wrong one. (REPLAY_CALIBRATION_FAKE_PROBE, which calibrate.cpp reads, fakes a register the probes found,
  to show the check by writing through it refuses it.)"""
  wanted = os.environ.get('REPLAY_CALIBRATION_FAKE')
  if not wanted:
    return
  name, value = wanted.split('=')
  parts = name.split()
  if parts[0] == 'result' and 'result' in facts:
    _, kind, key, index = parts
    facts['result'][(kind, int(key), int(index))] = facts['registers'].index(value)
  elif parts[0] == 'by_address' and 'by_address' in facts:
    _, key, index = parts
    facts['by_address'][(int(key), int(index))] = int(value)


def fingerprint(view, toolchain, jumps):
  h = hashlib.sha256()
  h.update(json.dumps({'view': view, 'toolchain': toolchain, 'jumps': jumps, 'fake': fakes()},
                      sort_keys=True).encode())
  for name in SOURCES:
    with open(os.path.join(HERE, name), 'rb') as f:
      h.update(name.encode() + b'\0' + f.read())
  return h.hexdigest()[:16]


def run_group(program, args):
  """One probe group's output as JSON, or {"crashed": ...} when its process didn't end well."""
  try:
    proc = subprocess.run([program] + args, capture_output=True, text=True, timeout=GROUP_TIMEOUT, check=False)
  except subprocess.TimeoutExpired:
    return {'crashed': f'no answer in {GROUP_TIMEOUT} s'}
  if proc.returncode != 0:
    return {'crashed': f'exit status {proc.returncode}', 'stderr': proc.stderr[-1000:]}
  try:
    return json.loads(proc.stdout)
  except ValueError:
    return {'crashed': 'unreadable output', 'stdout': proc.stdout[-1000:]}


def measure(view, program, jumps):
  """Every group's raw output."""
  raw = {'jump': {}}
  probes = ['plain', 'noexcept'] + (['hooked'] if view == 'implementation' else [])
  for how in jumps:
    raw['jump'][how] = {p: run_group(program, ['jump', how, p]) for p in probes}
  if view == 'implementation':
    for group in ('results', 'args', 'align'):
      raw[group] = run_group(program, [group])
  return raw


def settle(values):
  """The one value all observations agree on, or None."""
  values = set(values)
  return values.pop() if len(values) == 1 else None


def merge(view, toolchain, raw, jumps):
  """The facts, and the problems that have no fallback."""
  facts, problems = {}, []

  # The signal's way back: the first that came back with no destructor run, everywhere it was tried.
  tried = []
  for how in jumps:
    outcome = raw['jump'].get(how, {})
    bad = []
    for probe, got in outcome.items():
      if got.get('unavailable'):
        bad.append('unavailable on this system')
        break
      if 'crashed' in got:
        bad.append(f'{probe}: the process crashed ({got["crashed"]})')
      elif not got.get('came_back'):
        bad.append(f'{probe}: it did not come back')
      elif got.get('destroyed'):
        bad.append(f'{probe}: it ran {got["destroyed"]} destructor(s) of the frames it left')
    if not bad:
      facts['jump'] = how
      break
    tried.append(f'{how} ({"; ".join(bad)})')
  if 'jump' not in facts:
    problems.append('the not-implemented signal has no way back that returns to its mark without running the '
                    'destructors of the frames it leaves: ' + ', '.join(tried))

  if view != 'implementation':
    return facts, problems

  # Where a class returned by value arrives, by function kind, key and size.
  results = raw.get('results', {})
  if 'crashed' in results:
    problems.append(f'measuring where results arrive crashed ({results["crashed"]})')
    results = {}
  registers = results.get('registers', [])
  seen = {}
  for fn, key, size, variant, where, verified in results.get('probes', []):
    kind = 'member' if fn == 'member' else 'free'  # a static member is called as a free function is
    seen.setdefault((kind, key, size_index(size)), []).append(where)
    # A register found is a fact only if a marker written through it, as the
    # probe returned, reached the caller's object (calibrate.cpp).
    if verified is False:
      problems.append(f'a {fn} function\'s {size}-byte result of kind {key} ({variant}) seemed to arrive through '
                      f'{where}, but a marker written through {where} didn\'t reach the caller\'s object')
  table = {}
  for kind in ('member', 'free'):
    for key in range(KEYS):
      for index in range(SIZES):
        where = settle(seen.get((kind, key, index), []))
        if where == 'no pointer':
          table[(kind, key, index)] = NO_POINTER
        elif where in registers:
          table[(kind, key, index)] = registers.index(where)
        else:
          table[(kind, key, index)] = UNSETTLED
  facts['result'] = table
  facts['registers'] = registers

  # How a by-value class argument comes, by key and size, and who destroys it.
  args = raw.get('args', {})
  if 'crashed' in args:
    problems.append(f'measuring how by-value arguments come crashed ({args["crashed"]})')
    args = {}
  seen, destroyers = {}, []
  for key, size, variant, how, by_callee in args.get('probes', []):
    seen.setdefault((key, size_index(size)), []).append(how)
    if by_callee >= 0:
      destroyers.append(by_callee)
  facts['by_address'] = {}
  for key in range(KEYS):
    for index in range(SIZES):
      how = settle(seen.get((key, index), []))
      facts['by_address'][(key, index)] = 1 if how == 'address' else 0 if how == 'in place' else -1
  callee = settle(destroyers)
  if callee is None:
    problems.append('by-value arguments are destroyed sometimes by the function called and sometimes by its caller')
  facts['callee_destroys'] = bool(callee)

  # Stack alignment at a hook.
  align = raw.get('align', {})
  observed = [p[1] for p in align.get('probes', [])]
  if 'crashed' in align or not observed or any(o not in (True, False) for o in observed):
    problems.append(f'stack alignment could not be measured ({align.get("crashed") or observed})')
    observed = [True]
  facts['calls_aligned'] = all(observed)
  facts['realign_hooks'] = not facts['calls_aligned']
  x86_64 = (toolchain.get('arch') or toolchain.get('processor', '')).lower() in ('amd64', 'x86_64', 'x64')
  can_realign = toolchain.get('compiler') in ('GNU', 'Clang', 'AppleClang') and x86_64  # force_align_arg_pointer
  if facts['realign_hooks'] and not can_realign:
    problems.append('a call within a file arrives without the ABI\'s stack alignment, and this compiler can\'t '
                    'make Replay\'s hooks realign their stack')
  return facts, problems


def flatten(facts):
  """The facts as name -> value, for comparing two calibrations."""
  out = {}
  for name, value in facts.items():
    if name in ('result', 'by_address'):
      for k, v in value.items():
        out[f'{name} {" ".join(str(x) for x in k)}'] = v
    else:
      out[name] = value
  return out


def stored(facts):
  """The facts as JSON can hold them."""
  out = dict(facts)
  for name in ('result', 'by_address'):
    if name in out:
      out[name] = {' '.join(str(x) for x in k): v for k, v in out[name].items()}
  return out


def loaded(facts):
  out = dict(facts)
  for name in ('result', 'by_address'):
    if name in out:
      table = {}
      for k, v in out[name].items():
        parts = k.split(' ')
        table[tuple(p if not p.isdigit() else int(p) for p in parts)] = v
      out[name] = table
  return out


def changes(old, new):
  """What differs between two calibrations' facts, in words."""
  a, b = flatten(old), flatten(new)
  return [f'{k}: {a.get(k)} -> {b.get(k)}' for k in sorted(set(a) | set(b)) if a.get(k) != b.get(k)]


def c_string(s):
  return '"' + s.replace('\\', '\\\\').replace('"', '\\"') + '"'


def header(view, toolchain, fp, facts):
  """The view's calibration header."""
  summary = {'fingerprint': fp, 'toolchain': describe(toolchain), 'jump': facts.get('jump')}
  if view == 'implementation':
    summary['realign_hooks'] = facts['realign_hooks']
    summary['callee_destroys'] = facts['callee_destroys']
  lines = [
      f'// Replay\'s calibration of the {view} view\'s toolchain, written by calibrate.py: do not edit.',
      f'// {describe(toolchain)}',
      f'// Measured facts: REPLAY_HOME/.calibration/{fp}.json',
      '#pragma once',
      f'#define REPLAY_CALIBRATION_SUMMARY {c_string(json.dumps(summary))}',
      f'#define REPLAY_JUMP_RESTORE {1 if facts.get("jump") == "restore" else 0}',
  ]
  if view == 'implementation':
    lines += [
        f'#define REPLAY_REALIGN_HOOKS {1 if facts["realign_hooks"] else 0}',
        f'#define REPLAY_CALLEE_DESTROYS {1 if facts["callee_destroys"] else 0}',
        'namespace replay::calibration {',
        '// Where a class returned by value arrives, [member, free][key][size index]: the index of the register',
        '// a pointer to the caller\'s object comes in (replay_abi.hpp kRegisterNames), -1 none, -2 unsettled.',
        f'inline constexpr signed char result_where[2][{KEYS}][{SIZES}] = {{',
    ]
    for kind in ('member', 'free'):
      lines.append('  {')
      for key in range(KEYS):
        row = ', '.join(str(facts['result'][(kind, key, i)]) for i in range(SIZES))
        lines.append(f'    {{{row}}},')
      lines.append('  },')
    lines += ['};',
              '// How a by-value class argument comes, [key][size index]: 1 a pointer to the caller\'s copy,',
              '// 0 the object itself, -1 unsettled.',
              f'inline constexpr signed char by_address[{KEYS}][{SIZES}] = {{']
    for key in range(KEYS):
      row = ', '.join(str(facts['by_address'][(key, i)]) for i in range(SIZES))
      lines.append(f'  {{{row}}},')
    lines += ['};', '}  // namespace replay::calibration']
  return '\n'.join(lines) + '\n'


def self_check(bin_dir, generated, build):
  """Runs Replay's self-check in the implementation view: its result, as the runner wrote it."""
  recording = os.path.join(HERE, 'selfcheck', 'selfcheck.jsonl')
  proc = subprocess.run([sys.executable, os.path.join(HERE, 'replay_gen.py'), recording, 'implementation',
                         os.path.join(generated, 'selfcheck_generated.h')],
                        capture_output=True, text=True, check=False)
  if proc.returncode != 0:
    return {'status': 'ERROR', 'reason': 'map_failed', 'message': (proc.stdout + proc.stderr)[-2000:]}
  proc = subprocess.run(build + ['selfcheck_implementation'], capture_output=True, text=True, check=False)
  if proc.returncode != 0:
    return {'status': 'ERROR', 'reason': 'build_failed', 'message': (proc.stdout + proc.stderr)[-2000:]}
  with tempfile.TemporaryDirectory() as tmp:
    result_path = os.path.join(tmp, 'result.json')
    env = dict(os.environ, REPLAY_RECORDING=recording, REPLAY_RESULT=result_path)
    env.pop('REPLAY_CHECKS', None)
    try:
      proc = subprocess.run([os.path.join(bin_dir, 'selfcheck_implementation' + EXE)], env=env, capture_output=True,
                            text=True, timeout=GROUP_TIMEOUT, check=False)
    except subprocess.TimeoutExpired:
      return {'status': 'ERROR', 'reason': 'no_valid_result', 'message': f'no answer in {GROUP_TIMEOUT} s'}
    try:
      with open(result_path, encoding='utf-8') as f:
        return json.load(f)
    except (OSError, ValueError):
      return {'status': 'ERROR', 'reason': 'no_valid_result',
              'message': f'exit status {proc.returncode} without a result; stderr: {proc.stderr[-1500:]}'}


def self_check_problem(result):
  """What a self-check that didn't pass shows, in words, naming the record's note."""
  if result.get('status') == 'PASS':
    return None
  what = 'Replay\'s self-check'
  interaction = result.get('interaction')
  if isinstance(interaction, int):
    with open(os.path.join(HERE, 'selfcheck', 'selfcheck.jsonl'), encoding='utf-8') as f:
      records = [json.loads(line) for line in f if line.strip()][1:]
    if 0 < interaction <= len(records):
      what += f' of {records[interaction - 1].get("note", f"record {interaction}")}'
  return (f'{what} ended {result.get("status")} {result.get("reason", "")}: {result.get("message", "")}'
          + (f' (call {result["call"]})' if result.get('call') is not None else ''))


def main(argv):
  sep = argv.index('--')
  view, toolchain_file, bin_dir, generated = argv[:4]
  build = argv[sep + 1:]
  header_path = os.path.join(generated, f'replay_calibration_{view}.h')
  toolchain = read_toolchain(toolchain_file)
  jumps = jump_candidates()
  fp = fingerprint(view, toolchain, jumps)
  store = os.path.join(os.environ.get('REPLAY_HOME', HERE), '.calibration')
  os.makedirs(store, exist_ok=True)
  data_path = os.path.join(store, f'{fp}.json')
  if os.path.exists(data_path):
    with open(data_path, encoding='utf-8') as f:
      data = json.load(f)
  else:
    proc = subprocess.run(build + [f'calibrate_{view}'], capture_output=True, text=True, check=False)
    if proc.returncode != 0:
      sys.stderr.write(f'platform_check_failed: Replay\'s calibration program did not build with this toolchain '
                       f'({describe(toolchain)}):\n{(proc.stdout + proc.stderr)[-3000:]}\n')
      return 1
    raw = measure(view, os.path.join(bin_dir, f'calibrate_{view}' + EXE), jumps)
    facts, problems = merge(view, toolchain, raw, jumps)
    fake(facts)
    data = {'fingerprint': fp, 'view': view, 'toolchain': toolchain, 'jumps': jumps,
            'fake': fakes(),
            'measured': datetime.datetime.now(datetime.timezone.utc).isoformat(timespec='seconds'),
            'facts': stored(facts), 'problems': problems, 'raw': raw}
    if view == 'implementation' and not problems:
      with open(header_path, 'w', encoding='utf-8') as f:  # the self-check is built with it
        f.write(header(view, toolchain, fp, facts))
      data['selfcheck'] = self_check(bin_dir, generated, build)
      problem = self_check_problem(data['selfcheck'])
      if problem:
        problems.append(problem)
    # The last calibration of the same compiler and target: report what changed since.
    same = []
    for other in glob.glob(os.path.join(store, '*.json')):
      try:
        with open(other, encoding='utf-8') as f:
          d = json.load(f)
      except (OSError, ValueError):
        continue
      t = d.get('toolchain', {})
      if (d.get('view') == view and d.get('jumps') == jumps and d.get('fake', '') == data['fake']
          and d['fingerprint'] != fp and all(t.get(k) == toolchain.get(k) for k in ('compiler', 'target', 'path'))):
        same.append((d.get('measured', ''), d))
    if same:
      previous = max(same, key=lambda x: x[0])[1]
      changed = changes(loaded(previous['facts']), facts)
      data['changed_since'] = {'fingerprint': previous['fingerprint'], 'toolchain': previous['toolchain'],
                               'facts': changed}
      if changed:
        sys.stderr.write(f'calibration: {len(changed)} fact(s) changed since {describe(previous["toolchain"])}:\n  '
                         + '\n  '.join(changed[:40]) + '\n')
    # Written whole, then renamed into place: another build reading the store
    # at the same time never sees a file half written.
    partial = f'{data_path}.{os.getpid()}.partial'
    with open(partial, 'w', encoding='utf-8') as f:
      json.dump(data, f, indent=1)
    os.replace(partial, data_path)
  if data['problems']:
    sys.stderr.write(f'platform_check_failed: on this toolchain ({describe(toolchain)}): '
                     + '; '.join(data['problems']) + f' (facts in {data_path})\n')
    return 1
  with open(header_path, 'w', encoding='utf-8') as f:
    f.write(header(view, toolchain, fp, loaded(data['facts'])))
  return 0


if __name__ == '__main__':
  sys.exit(main(sys.argv[1:]))
