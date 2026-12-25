"""Writes the header the C++ runner includes as REPLAY_GENERATED.

Usage: python replay_gen.py <recording.jsonl> <surface|implementation> <output.h>

From the recording's identifiers (through its symbol-table), it emits one map
entry per function the recording names:

- a top-level method, or a function a `check` calls:
  replay::method<replay::sig<P...>::of(&C::f)>, or csig for a const one, so
  the parameter types choose the overload and the return type is deduced;
- a top-level constructor: replay::constructor<C, P...>, since constructors
  have no address;
- in the implementation view, each function in `calls` or a result written as
  a call becomes replay::hooked_method or replay::hooked_constructor instead;
- a dotted name bound by a constructor in `calls`, such as s.a_, becomes a
  pointer to that (possibly private) member, taken in an explicit
  instantiation, which access checking doesn't apply to.

It also emits a replay::builder per constructor a result's `value` names, a
replay::exception_type or replay::exception_ctor per `exception`, and, in the
implementation view, replay::assignments for each function whose result is
copied or moved into a name, which hooks the returned type's copy and move
assignment operators.

Exits 2 with a message on stderr if the recording is invalid.
"""

import json
import re
import sys

IDENT = re.compile(r'^(?P<cls>[A-Za-z_]\w*(?:::[A-Za-z_]\w*)*)::(?P<name>~?[A-Za-z_]\w*)'
                   r'\((?P<params>[^()]*)\)(?P<const>\s+const)?$')


class Invalid(Exception):
  """The recording can't be turned into a map."""


def parse(identifier):
  if identifier.startswith('new '):  # a `new` expression: the same constructor, told apart at run time
    f = parse(identifier[4:])
    if not f['ctor']:
      raise Invalid(f'{identifier!r}: only a constructor can be a new expression')
    f['new_id'] = identifier
    return f
  m = IDENT.match(identifier)
  if not m:
    raise Invalid(f'{identifier!r} is not a C++ function identifier this proof handles')
  params = [p.strip() for p in m['params'].split(',')] if m['params'].strip() else []
  cls = m['cls']
  return {'id': identifier, 'cls': cls, 'name': m['name'], 'params': params,
          'const': bool(m['const']), 'ctor': m['name'] == cls.split('::')[-1]}


def pointer(f):
  """The pointer to member function f, its overload chosen by its parameter types."""
  sig = 'csig' if f['const'] else 'sig'
  return f'replay::{sig}<{", ".join(f["params"])}>::of(&{f["cls"]}::{f["name"]})'


def entry(f, hooked):
  cls_params = ', '.join([f['cls']] + f['params'])
  if f['ctor'] and hooked:
    plain = 'true' if f.get('plain_named', True) else 'false'
    return (f'replay::hooked_constructor<{cls_params}>("{f["id"]}", "{f["cls"]}", '
            f'"{f.get("new_named", "")}", {plain})')
  if f['ctor']:
    return f'replay::constructor<{cls_params}>("{f["id"]}", "{f["cls"]}")'
  kind = 'hooked_method' if hooked else 'method'
  return f'replay::{kind}<{pointer(f)}>("{f["id"]}", "{f["cls"]}")'


def generate(recording, view):
  lines = []
  with open(recording, encoding='utf-8') as fh:
    for number, line in enumerate(fh, 1):
      if line.strip():
        try:
          lines.append(json.loads(line))
        except json.JSONDecodeError as e:
          raise Invalid(f'recording line {number}, column {e.colno}: {e.msg}') from e
  config, records = lines[0], lines[1:]
  table = config.get('symbol-table', {})
  implementation = view == 'implementation'

  def full(fn):
    return table.get(fn, fn)

  top, hooked, checked, members = {}, {}, {}, {}  # members: (owner class, member) -> member type
  builders, exceptions, transfers = {}, {}, {}
  classes = {}  # plain name -> class of the object a top-level constructor bound

  def member(name, member_type):
    """A dotted name's member, reached through a pointer to it (one per class member, however many objects)."""
    owner, member_name = name.split('.', 1)
    if owner not in classes:
      raise Invalid(f'{name}: {owner} is not bound by a top-level constructor')
    members.setdefault((classes[owner], member_name), member_type)

  def result_parts(entry_, matched):
    """Check calls, values and exceptions of one record or call."""
    if 'exception' in entry_:
      form = entry_['exception']
      if isinstance(form, dict):
        g = parse(full(form['fn']))
        exceptions[g['id']] = f'replay::exception_ctor<{", ".join([g["cls"]] + g["params"])}>("{g["id"]}")'
      else:
        exceptions[form] = f'replay::exception_type<{form}>("{form}")'
    if matched:  # an argument copied or moved into a by-value parameter: hook that type's constructors
      params = parse(full(entry_['fn']))['params']
      for k, form in enumerate(entry_.get('pargs', [])):
        if isinstance(form, dict) and ('copy' in form or 'move' in form) and k < len(params):
          t = params[k]
          transfers[f'ctor {t}'] = f'replay::copy_constructors<{t}>("{t}")'
    result = entry_.get('result')
    if not isinstance(result, dict):
      return
    for chk in result.get('check', []):
      g = parse(full(chk['fn']))
      checked[g['id']] = g
    if matched and 'value' in result:
      g = parse(full(result['value']['fn']))
      builders[g['id']] = f'replay::builder<{", ".join([g["cls"]] + g["params"])}>("{g["id"]}")'
    if matched and ('copy' in result or 'move' in result):
      f = parse(full(entry_['fn']))
      transfers[f['id']] = f'replay::assignments<{pointer(f)}>()'
    if matched and '.' in result.get('set', ''):  # a member initialised in place from the result
      member(result['set'], f'replay::RetOf<{pointer(parse(full(entry_["fn"])))}>')

  for rec in records:
    f = parse(full(rec['fn']))
    if 'new_id' in f:
      raise Invalid(f'{f["new_id"]}: a top-level record is a plain construction, never a new expression')
    top[f['id']] = f
    if f['ctor'] and 'ctor' in rec:
      classes[rec['ctor']['set']] = f['cls']
    result_parts(rec, False)
    if not implementation:
      continue
    entries = list(rec.get('calls', []))
    if isinstance(rec.get('result'), dict) and 'fn' in rec['result']:
      entries.append(rec['result'])
    for c in entries:
      g = parse(full(c['fn']))
      h = hooked.setdefault(g['id'], dict(g, plain_named=False, new_named=''))
      if 'new_id' in g:
        h['new_named'] = g['new_id']  # one hook serves both forms of a constructor
      else:
        h['plain_named'] = True
      result_parts(c, True)
      name = c.get('ctor', {}).get('set', '')
      if g['ctor'] and '.' in name:
        member(name, g['cls'])

  out = [f'// Generated by replay_gen.py from {recording.replace(chr(92), "/").split("/")[-1]} '
         f'for the {view} view; do not edit.',
         '#pragma once', '', '#include <replay_detail.hpp>', '']
  init = config.get('init')
  if init:
    out.append(f'#include "{init["file"]}"')
    out.append(f'#define SETUP_CALL {init.get("setup") or "(void)0"}')
    out.append(f'#define TEARDOWN_CALL {init.get("teardown") or "(void)0"}')
  else:
    out += ['#define SETUP_CALL (void)0', '#define TEARDOWN_CALL (void)0']
  out.append('')
  tags = []
  for (owner_cls, member_name), member_type in members.items():
    tag = f'M_{owner_cls.replace("::", "_")}_{member_name}'
    tags.append((tag, owner_cls, member_name))
    out.append(f'namespace replay_generated {{ struct {tag} {{ using type = {member_type} {owner_cls}::*; }}; }}')
    out.append(f'template struct replay::Steal<replay_generated::{tag}, &{owner_cls}::{member_name}>;')
  out += ['', 'static const replay::SymbolMap symbol_map = replay::make_map(', '    {']
  for fid, f in top.items():
    if fid not in hooked:
      out.append(f'        {entry(f, False)},')
  for f in hooked.values():
    out.append(f'        {entry(f, True)},')
  for fid, f in checked.items():
    if fid not in hooked and fid not in top:
      out.append(f'        {entry(f, False)},')
  out += ['    },', '    {']
  for tag, owner_cls, member_name in tags:
    out.append(f'        replay::member<replay_generated::{tag}, {owner_cls}>("{owner_cls}", "{member_name}"),')
  out += ['    },', '    {']
  out += [f'        {b},' for b in builders.values()]
  out += ['    },', '    {']
  out += [f'        {x},' for x in exceptions.values()]
  out += ['    },', '    {']
  out += [f'        {t},' for t in transfers.values()]
  out += ['    });', '']
  return '\n'.join(out)


def main():
  recording, view, output = sys.argv[1:4]
  try:
    text = generate(recording, view)
  except (Invalid, ValueError, KeyError, IndexError) as e:
    print(f'replay_gen: {e}', file=sys.stderr)
    return 2
  with open(output, 'w', encoding='utf-8') as fh:
    fh.write(text)
  return 0


if __name__ == '__main__':
  sys.exit(main())
