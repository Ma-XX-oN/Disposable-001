"""The proof's cases, as harness/cases-<lang>.jsonl holds them: read, and resolved for one toolchain.

Each line of a cases file is one JSON object:

- a case: `name`, the code `state`, the `recording`, the `view`, and `expect`,
  the result fields it checks ('a.b' looks inside; `status` defaults to PASS);
  a field may expect {"prefix": s} or {"contains": s} of a string. Optional:
  `markers` (true: init's setup and teardown markers are checked afterwards,
  teardown's present exactly when the case expects a PASS; "no-teardown":
  setup's alone), `env` (its own environment), `own_build` (C++: built in a
  working copy of its own through the recording's build command, because its
  build is what it tests), `note`, and `on`: overrides for some toolchains,
  each {"when": "<tags>", "expect": {...}, "env": {...}}, applied in order
  where every tag in `when` is the toolchain's, a null removing a field;
- a case of another kind: {"kind": "production"} (the code built for
  production, with nothing of Replay's), or {"kind": "facts", "of": <case>}
  (C++: the facts calibration measured for that case's view);
- {"section": text}: a heading for the cases after it.

A toolchain's tags: its system (windows, linux, macos), architecture (x64,
arm64) and, for C++, compiler (msvc, gcc, clang; mingw too for MinGW).
"""

import json
import os

HERE = os.path.dirname(os.path.abspath(__file__))
PROOF = os.path.dirname(HERE)


def load(lang):
  """The language's cases, in order, each with its id (c000..., p000...)."""
  out = []
  with open(os.path.join(HERE, f'cases-{lang}.jsonl'), encoding='utf-8') as f:
    for line in f:
      e = json.loads(line)
      if 'name' in e:
        e['id'] = f'{lang[0]}{len(out):03d}'
        out.append(e)
  return out


def resolve(e, tags):
  """A case's expected fields and environment on a toolchain with these tags."""
  expect, env = dict(e.get('expect', {})), dict(e.get('env', {}))
  for o in e.get('on', []):
    if set(o['when'].split()) <= set(tags):
      for k, v in o.get('expect', {}).items():
        if v is None:
          expect.pop(k, None)
        else:
          expect[k] = v
      env.update(o.get('env', {}))
  if e.get('kind') is None:
    expect.setdefault('status', 'PASS')
  return expect, env


def recording(lang, name):
  return os.path.join(PROOF, lang, 'src', 'recordings', name + '.jsonl')


def has_checks(lang, name):
  """Whether a recording's records have a `check` anywhere: such a recording runs again without them."""
  def any_check(v):
    if isinstance(v, dict):
      return 'check' in v or any(any_check(x) for x in v.values())
    if isinstance(v, list):
      return any(any_check(x) for x in v)
    return False
  with open(recording(lang, name), encoding='utf-8') as f:
    f.readline()
    for line in f:
      try:
        if any_check(json.loads(line)):
          return True
      except ValueError:
        pass  # a malformed line is Replay's to report
  return False
