"""Writes the header the C++ runner includes as REPLAY_GENERATED.

Usage: python replay_gen.py <recording.jsonl> <surface|implementation> <output.h>

The header holds, in order:

- the recording's `imports`, each checked to be one #include line and nothing
  else (REPLAY.md "JSONL recording format");
- SETUP_CALL and TEARDOWN_CALL, from `init`;
- pointers to the private members that dotted names reach, taken in explicit
  instantiations, which access checking doesn't apply to;
- the map: one entry per function the recording names (replay::method or
  replay::constructor for top-level calls and checks; in the implementation
  view, replay::hooked_method or replay::hooked_constructor for each function
  in `calls` or a result written as a call);
- one replay::value per value the recording writes, at its place: "r3" is the
  fourth top-level record, "r3c1" its second matched call, "r3k0" the first
  check on its result, and ".a2", ".o2", ".res" and ".val" a value passed in,
  an out parameter's value, a result and a played-back object. Each holds a
  function returning the value, compiled from the JSON as the program would
  write it (REPLAY.md "C++ objects and constructors", Values): a string,
  number, boolean or null as its literal, an array as a braced list, an
  object as a braced list of key-value pairs, {"type": T, "value": v} as
  T{...}, {"type": T, "pargs": [...]} as T(...) and {"symbol": name} as that
  name; and, where the value is checked, a function comparing it with
  operator==, or by the call, operator or list of calls its `compare` gives,
  {"use": "actual"} standing for the actual value and {"use": "expected"} or
  {"use": "value"} for the recorded one, with a second function checking that
  the recorded value passes its own compare;
- one replay::exception per exception, with code that throws it (where it can
  be played back) and catches that type;
- in the implementation view, replay::assignments and replay::copy_constructors
  for results and arguments copied or moved into a name.

Numbers keep the text the recording writes them in. `note` is ignored.
Exits 2 with a message on stderr if the recording is invalid.
"""

import json
import re
import sys

IDENTIFIER = re.compile(r'[A-Za-z_]\w*')
OPERATOR = re.compile(r'operator\s*(?:\(\)|\[\]|new\s*\[\]|delete\s*\[\]|new|delete|->\*|->|<=>|<<=|>>=|<<|>>|<=|>=|==|!=|'
                      r'&&|\|\||\+\+|--|[-+*/%^&|]=|[-+*/%^&|~!=<>,]|""\s*_\w+)')
CONVERSION = re.compile(r'operator\s+[A-Za-z_:][^()]*')
INCLUDE = re.compile(r'^#include\s*(?:"[^"\n]+"|<[^>\n]+>)$')
FORM_KEYS = ('set', 'get', 'copied', 'moved', 'fn', 'obj')
FLOATS = ('float', 'double', 'long double')


class Invalid(Exception):
  """The recording can't be turned into a map."""


class Num(str):
  """A JSON number, kept as the text the recording writes it in."""


def without_notes(value):
  if isinstance(value, dict):
    return {k: without_notes(v) for k, v in value.items() if k != 'note'}
  if isinstance(value, list):
    return [without_notes(v) for v in value]
  return value


def split_params(text):
  """A parameter list split at its top-level commas, not those inside template arguments or parentheses."""
  out, depth, current = [], 0, ''
  for ch in text:
    depth += {'<': 1, '>': -1, '(': 1, ')': -1}.get(ch, 0)
    if ch == ',' and depth == 0:
      out.append(current.strip())
      current = ''
    else:
      current += ch
  if current.strip():
    out.append(current.strip())
  return out


def split_call(text):
  """(name, parameter list) of `name(params)`: the last top-level parentheses, which may nest, as in
  `pick(bool (*)(int, int))`; None if it isn't one."""
  if not text.endswith(')'):
    return None
  depth = 0
  for i in range(len(text) - 1, -1, -1):
    depth += {')': 1, '(': -1}.get(text[i], 0)
    if depth == 0:
      return text[:i].strip(), text[i + 1:-1]
  return None


def templated(text):
  """Whether text is an identifier, with template arguments or not, as in `Box` or `Box<std::pair<int, int>>`."""
  m = IDENTIFIER.match(text)
  if not m:
    return False
  rest, depth = text[m.end():], 0
  if not rest:
    return True
  if rest[0] != '<' or rest[-1] != '>':
    return False
  for ch in rest:
    depth += {'<': 1, '>': -1}.get(ch, 0)
    if depth < 0:
      return False
  return depth == 0


def scopes(text):
  """text split at its `::`, outside template arguments."""
  parts, depth, start, i = [], 0, 0, 0
  while i < len(text):
    if text[i] == '<':
      depth += 1
    elif text[i] == '>':
      depth -= 1
    elif depth == 0 and text.startswith('::', i):
      parts.append(text[start:i])
      i += 2
      start = i
      continue
    i += 1
  return parts + [text[start:]]


def split_name(text):
  """(class or namespace, name) of a function's qualified name, or None. The name is an identifier, with
  template arguments or not (`max<int>`), a destructor, an operator (`operator[]`) or a conversion
  function (`operator bool`); each scope is an identifier, with template arguments or not (`Box<int>`)."""
  m = re.match(r'^(?:(?P<cls>.*)::)?(?P<op>operator(?!\w).*)$', text)
  if m:
    name = m['op']
    if not (OPERATOR.fullmatch(name) or CONVERSION.fullmatch(name)):
      return None
    cls = m['cls'] or ''
  else:
    *outer, name = scopes(text)
    cls = '::'.join(outer)
    if not (templated(name) or (name.startswith('~') and IDENTIFIER.fullmatch(name[1:]))):
      return None
  if cls and not all(templated(part) for part in scopes(cls)):
    return None
  return cls, name


def parse(identifier):
  """A function identifier: a member (`C::f(int) const`), a constructor, a free function (`f(int)`,
  `ns::f(int)`) or a static member, the last two alike; any of them an operator (`C::operator[](int)`) or a
  conversion function (`C::operator bool() const`), and with template arguments (`Box<int>::get() const`,
  `biggest<int>(int, int)`)."""
  for prefix, key in (('new[] ', 'new_array_id'), ('new ', 'new_id')):
    if identifier.startswith(prefix):  # a `new` expression: the same constructor, told apart at run time
      f = parse(identifier[len(prefix):])
      if not f['ctor']:
        raise Invalid(f'{identifier!r}: only a constructor can be a new expression')
      f[key] = identifier
      return f
  text, const = identifier, False
  if text.endswith(' const'):
    text, const = text[:-len(' const')].rstrip(), True
  call = split_call(text)
  names = split_name(call[0]) if call else None
  if not names:
    raise Invalid(f'{identifier!r} is not a C++ function identifier this proof handles')
  cls, name = names
  # A constructor is named after its class, without the class's template arguments: Box<int>::Box.
  ctor = bool(cls) and name == scopes(cls)[-1].split('<', 1)[0]
  return {'id': identifier, 'cls': cls, 'name': name, 'params': split_params(call[1]), 'const': const, 'ctor': ctor}


def pointer(f):
  """The pointer to f, a member or a free function, its overload chosen by its parameter types."""
  sig = 'csig' if f['const'] else 'sig'
  name = f'{f["cls"]}::{f["name"]}' if f['cls'] else f['name']
  return f'replay::{sig}<{", ".join(f["params"])}>::of(&{name})'


def arg_type(f, i):
  """Parameter i's type: as the identifier spells it for a constructor, else through the member pointer."""
  if i >= len(f['params']):
    raise Invalid(f'{f["id"]} takes {len(f["params"])} arguments, the recording gives more')
  return f['params'][i] if f['ctor'] else f'replay::ArgT<{pointer(f)}, {i}>'


def ret_type(f):
  return f'replay::RetT<{pointer(f)}>'


def entry(f, hooked):
  cls_params = ', '.join([f['cls']] + f['params'])
  if f['ctor'] and hooked:
    plain = 'true' if f.get('plain_named', True) else 'false'
    return (f'replay::hooked_constructor<{cls_params}>("{f["id"]}", "{f["cls"]}", '
            f'"{f.get("new_named", "")}", {plain}, "{f.get("new_array_named", "")}")')
  if f['ctor']:
    return f'replay::constructor<{cls_params}>("{f["id"]}", "{f["cls"]}")'
  kind = 'hooked_method' if hooked else 'method'
  return f'replay::{kind}<{pointer(f)}>("{f["id"]}", "{f["cls"]}")'


# ---- values, as the program would write them -------------------------------------

QUALIFIED = re.compile(r'^(?:::)?[A-Za-z_]\w*(?:::[A-Za-z_]\w*)*$')
PLACEHOLDERS = ('actual', 'expected', 'value')
OPERATORS = ('<', '<=', '>', '>=', '==', '!=')


def is_value_form(form):
  """Whether a form is a value the generated code makes or checks (engine.cpp's value_form)."""
  if not isinstance(form, dict):
    return True  # a literal, null among them, or an array
  if any(k in form for k in FORM_KEYS):
    return False
  if 'type' in form or 'epsilon' in form:
    return any(k in form for k in ('value', 'expected', 'pargs'))
  return True


def c_string(s):
  """A C++ string literal; bytes outside printable ASCII as octal escapes, which can't run into what follows."""
  out = ['"']
  for b in s.encode('utf-8'):
    c = chr(b)
    if c in '"\\':
      out.append('\\' + c)
    elif 0x20 <= b < 0x7F and c != '?':
      out.append(c)
    else:
      out.append('\\%03o' % b)
  out.append('"')
  return ''.join(out)


def number(text):
  """A JSON number as a C++ literal: the same text; an integer too big for long long gets ULL."""
  if re.fullmatch(r'-?\d+', text) and int(text) > 9223372036854775807:
    return text + 'ULL'
  return text


def literal(form, t=None):
  """A JSON number as the literal a program would write where a t goes: a long double one keeps its digits."""
  if t and any(c in form for c in '.eE'):  # a double, or a long double where one goes
    return f'replay::real<{t}>({form}, {form}L)'
  return number(form)


def render(form, t=None):
  """The C++ expression for a recorded value at a position of type t (None inside a construction).

  A bare string or number goes through replay::text or replay::number, which
  make it an ERROR where a character goes, since a character is written with
  its type, {"type": "char", "value": "a"} (REPLAY.md "C++ objects and
  constructors", Values).
  """
  if isinstance(form, bool):
    return 'true' if form else 'false'
  if form is None:
    return 'nullptr'
  if isinstance(form, Num):
    return f'replay::number<{t}>({literal(form, t)})' if t else literal(form)
  if isinstance(form, str):
    lit = c_string(form)
    return f'replay::text<{t}>({lit})' if t else lit
  if isinstance(form, list):
    elem = f'replay::Elem<{t}>' if t else None
    return '{' + ', '.join(render(e, elem) for e in form) + '}'
  if not isinstance(form, dict):
    raise Invalid(f'{form!r} is not a value')
  if set(form) == {'get'} and isinstance(form['get'], str):  # a name inside a value: looked up at run time
    return f'replay::bound<{t}>("{form["get"]}")' if t else f'replay::bound_any("{form["get"]}")'
  if any(k in form for k in FORM_KEYS):
    raise Invalid(f'{json.dumps(form)} is not a value the generated code can make')
  if 'symbol' in form:
    if not isinstance(form['symbol'], str) or not QUALIFIED.match(form['symbol']) or len(form) != 1:
      raise Invalid(f'{json.dumps(form)}: a symbol is a qualified name and nothing else')
    return form['symbol']
  if 'compare' in form:
    return render(value_part(form), t)
  if 'type' in form and function_type(form['type']):
    return function_value(form)
  if 'type' in form:
    x = form['type']
    if 'pargs' in form:
      return f'{x}(' + ', '.join(render(a) for a in form['pargs']) + ')'
    v = form.get('value', form.get('expected'))
    if x in FLOATS and v in ('NaN', 'Infinity', '-Infinity'):
      limit = 'quiet_NaN' if v == 'NaN' else 'infinity'
      return f'{"-" if v == "-Infinity" else ""}std::numeric_limits<{x}>::{limit}()'
    if isinstance(v, list):
      return f'{x}{{' + ', '.join(render(e, f'replay::Elem<{x}>') for e in v) + '}'
    if isinstance(v, Num):  # the type is named, so a character's code is fine here (Num is a str: first)
      return f'{x}{{{literal(v, x)}}}'
    if isinstance(v, str):  # a character written with its type, or a string, as in T{"..."}
      return f'{x}{{replay::typed_text<{x}>({c_string(v)})}}'
    return f'{x}{{{render(v, x)}}}'
  if 'epsilon' in form:
    return render(form['expected'], t)
  return '{' + ', '.join('{' + render(k) + ', ' + render(v) + '}' for k, v in form.items()) + '}'


def function_type(text):
  """Whether a `type` is a function type, such as `bool(int, int)`: its return type, then its parameters."""
  call = split_call(text) if isinstance(text, str) else None
  return bool(call) and bool(call[0]) and '(' not in call[0]


def function_value(form):
  """A function passed as a value (REPLAY.md "Arguments"): {"type": "bool(int, int)", "value":
  "less(int, int)"} is a pointer to the function `value` names, its overload chosen by the type."""
  call = split_call(form.get('value')) if isinstance(form.get('value'), str) else None
  if not call or not QUALIFIED.match(call[0]):
    raise Invalid(f'{json.dumps(form)}: a function is written as its type and, in "value", its name and '
                  'parameters, such as "less(int, int)"')
  want = [p.replace(' ', '') for p in split_params(split_call(form['type'])[1])]
  if [p.replace(' ', '') for p in split_params(call[1])] != want:
    raise Invalid(f'{json.dumps(form)}: the function\'s parameters and the type\'s differ')
  return f'static_cast<std::add_pointer_t<{form["type"]}>>(&{call[0]})'


def type_only(form):
  """Whether a form is a type alone, such as {"type": "Less"}: unchecked where Replay checks, and built with
  its default construction, T{}, where Replay makes one (REPLAY.md "Arguments")."""
  return isinstance(form, dict) and 'type' in form and not any(
      k in form for k in ('value', 'expected', 'pargs', 'epsilon', 'compare') + FORM_KEYS)


def written(form, key):
  """The value a set, out or in/out form writes under `key`, keeping its type.

  Its `compare` goes with it where that checks `key`: the form's `expected`,
  or its `value` when it has no `expected`. The other value goes along too,
  for the compare's placeholders. So an in/out parameter's value going in is
  compared by equality.
  """
  extra = {k: form[k] for k in ('type',) if k in form}
  if 'compare' in form and (key == 'expected' or 'expected' not in form):
    extra.update({k: form[k] for k in ('compare', 'value', 'expected') if k in form})
  return dict(extra, **{key: form[key]}) if extra else form[key]


def part_key(form):
  """Which of a `compare` form's keys holds the value it compares: `expected` or `value`."""
  key = 'expected' if 'expected' in form else 'value'
  if key not in form:
    raise Invalid(f'{json.dumps(form)}: a compare needs the expected value or value it compares')
  return key


def value_part(form):
  """A `compare` form's value: its `expected` or `value`, with its type."""
  key = part_key(form)
  return {'type': form['type'], key: form[key]} if 'type' in form else form[key]


def placeholder(form):
  """'actual', 'expected' or 'value' for a placeholder such as {"use": "actual"}, else None."""
  if not (isinstance(form, dict) and 'use' in form):
    return None
  if len(form) != 1 or form['use'] not in PLACEHOLDERS:
    raise Invalid(f'{json.dumps(form)}: "use" stands for "actual", "expected" or "value", and nothing else')
  return form['use']


def compare_calls(form):
  """A form's `compare` as a list: its one call, or its list of calls, which mustn't be empty."""
  cmp = form['compare']
  calls = cmp if isinstance(cmp, list) else [cmp]
  if not calls:
    raise Invalid(f'{json.dumps(form)}: a compare list needs at least one call')
  return calls


def compare_check(form, actual, expected, t, depth):
  """A C++ condition: the calls in `form`'s compare, their placeholders filled in and their results checked.

  `{"use": "actual"}` stands for `actual`, and `{"use": "expected"}` or
  `{"use": "value"}` for the form's own value under that key: `expected`, the
  value compared, or the form's other value, made at type t. An operator is
  applied as the code would write it, `pargs[0]` on its left. In a list, the
  first call that fails is noted for the report.
  """
  key = part_key(form)
  conditions = []
  for cmp in compare_calls(form):
    fn = cmp.get('fn') if isinstance(cmp, dict) else None
    if not isinstance(fn, str) or not (fn in OPERATORS or QUALIFIED.match(fn)):
      raise Invalid(f'compare {json.dumps(cmp)}: "fn" must name a function or a comparison operator, '
                    'and nothing else')
    if 'result' not in cmp:
      raise Invalid(f'compare {json.dumps(cmp)}: its "result" says what the call must return')
    args = []
    for a in cmp.get('pargs', []):
      kind = placeholder(a)
      if kind == 'actual':
        args.append(actual)
      elif kind == key:
        args.append(expected)
      elif kind:
        if kind not in form:
          raise Invalid(f'compare {fn}: {{"use": "{kind}"}} names a "{kind}" the form doesn\'t have')
        other = {'type': form['type'], kind: form[kind]} if 'type' in form else form[kind]
        args.append(f'[]() -> {t} {{ return {render(other, t)}; }}()')
      else:
        args.append(render(a))
    if fn in OPERATORS:
      if len(args) != 2 or cmp.get('nargs'):
        raise Invalid(f'compare {fn}: an operator takes exactly two pargs, the left-hand side first')
      call = f'({args[0]} {fn} {args[1]})'
    else:
      call = f'{fn}({", ".join(args)})'
    conditions.append(result_check(cmp['result'], call, depth + 1))
  if not isinstance(form['compare'], list):
    return conditions[0]
  steps = ' '.join(f'if (!({c})) return replay::compare_failed({k});' for k, c in enumerate(conditions, 1))
  return f'[&]() -> bool {{ {steps} return true; }}()'


def result_check(form, call, depth):
  """A C++ condition checking what `call` returns: equal to a value, or by a `compare` of its own."""
  a, e, t = f'a{depth}', f'e{depth}', f'T{depth}'
  if isinstance(form, dict) and 'compare' in form:
    return (f'[&](const auto& {a}) -> bool {{ using {t} = std::decay_t<decltype({a})>; '
            f'const {t} {e} = []() -> {t} {{ return {render(value_part(form), t)}; }}(); '
            f'return {compare_check(form, a, e, t, depth)}; }}({call})')
  return (f'[&](const auto& {a}) -> bool {{ using {t} = std::decay_t<decltype({a})>; '
          f'return replay::equals<{t}>({a}, []() -> {t} {{ return {render(form, t)}; }}()); }}({call})')


def exact(form):
  """Whether a set form's `expected` is the value itself, not one a `compare` or `epsilon` lets differ."""
  return isinstance(form, dict) and 'compare' not in form and 'epsilon' not in form


def value_entry(path, t, form, make, check, epsilon=None, recorded=False):
  """A value position's entry: how to make it, check it and self-check it; with `recorded`, for a set with an
  exact `expected`, the recorded value its name stands for, made in place, so nothing is copied."""
  p = f'replay::Plain<{t}>'
  expr = render(form, t)
  mk = f'+[]() -> {p} {{ return {expr}; }}' if make else 'nullptr'
  rec = (f'+[]() -> std::shared_ptr<const replay::TypedValue> {{ return replay::typed_made<{p}>('
         f'+[]() -> {p} {{ return {expr}; }}); }}') if recorded else 'nullptr'
  self_check = 'nullptr'
  if not check:
    eq = 'nullptr'
  elif isinstance(form, dict) and 'compare' in form:
    made = f'[]() -> {p} {{ return {expr}; }}()'
    condition = compare_check(form, 'a0', 'e0', p, 0)
    eq = (f'+[](const void* a) -> bool {{ const {p}& a0 = *static_cast<const {p}*>(a); '
          f'const {p} e0 = {made}; return {condition}; }}')
    if make:  # checked and made: a value in calls, which playback returns after this check of its own
      self_check = f'+[]() -> bool {{ const {p} a0 = {made}; const {p} e0 = {made}; return {condition}; }}'
  elif epsilon is not None:
    eq = (f'+[](const void* a) -> bool {{ return replay::within(*static_cast<const {p}*>(a), {expr}, '
          f'{number(epsilon)}); }}')
  else:
    eq = (f'+[](const void* a) -> bool {{ return replay::equals<{p}>(*static_cast<const {p}*>(a), '
          f'[]() -> {p} {{ return {expr}; }}()); }}')
  return f'replay::value<{t}>("{path}", {mk}, {eq}, {self_check}, {rec})'


def exception_entry(path, form, can_raise):
  if isinstance(form, str):
    e, thrown = form, f'{form}()'
  elif isinstance(form, dict) and 'type' in form:
    e = form['type']
    thrown = render(form) if ('pargs' in form or 'value' in form) else f'{e}()'
  else:
    raise Invalid(f'exception {json.dumps(form)}: write it as its type, or as a value with "type" '
                  '(the constructor-call form is retired)')
  raise_fn = f'+[] {{ throw {thrown}; }}' if can_raise else 'nullptr'
  return f'replay::exception<{e}>("{path}", "{e}", {raise_fn})'


def generate(recording, view):
  lines = []
  with open(recording, encoding='utf-8') as fh:
    for number_, line in enumerate(fh, 1):
      if line.strip():
        try:
          lines.append(without_notes(json.loads(line, parse_int=Num, parse_float=Num)))
        except json.JSONDecodeError as e:
          raise Invalid(f'recording line {number_}, column {e.colno}: {e.msg}') from e
  config, records = lines[0], lines[1:]
  table = config.get('symbol-table', {})
  implementation = view == 'implementation'

  def full(fn):
    return table.get(fn, fn)

  top, hooked, checked, members = {}, {}, {}, {}  # members: (owner class, member) -> member type
  values, exceptions, transfers = {}, {}, {}
  classes = {}  # plain name -> class of the object a top-level constructor bound

  def member(name, member_type):
    """A dotted name's member, reached through a pointer to it (one per class member, however many objects)."""
    owner, member_name = name.split('.', 1)
    if owner not in classes:
      raise Invalid(f'{name}: {owner} is not bound by a top-level constructor')
    members.setdefault((classes[owner], member_name), member_type)

  def add_value(path, t, form, make, check, epsilon=None, recorded=False):
    values[path] = value_entry(path, t, form, make, check, epsilon, recorded)

  def result_values(result, f, base, matched):
    """The values in a result form: checked, and made when the call is played back; its checks' values."""
    if not isinstance(result, dict) or 'fn' not in result:
      r = None if f['ctor'] else ret_type(f)
      eps = result.get('epsilon') if isinstance(result, dict) else None
      if r and is_value_form(result):
        add_value(f'{base}.res', r, result, matched, True, eps)
      elif r and isinstance(result, dict) and 'set' in result and 'expected' in result:
        add_value(f'{base}.res', r, written(result, 'expected'), matched, True, eps, exact(result))
      elif r and matched and isinstance(result, dict) and 'from' in result:
        # A played-back smart pointer from the function that makes objects
        # for its deleter, called for real: a std::unique_ptr with a deleter
        # of its own, or a std::shared_ptr whose recording names `from`.
        src = result['from']
        g = parse(full(src['fn']))
        args = ', '.join(render(a, arg_type(g, n)) for n, a in enumerate(src.get('pargs', [])))
        name = f'{g["cls"]}::{g["name"]}' if g['cls'] else g['name']
        values[f'{base}.val'] = (f'replay::from_value<{r}>("{base}.val", '
                                 f'+[]() -> replay::Plain<{r}> {{ return {name}({args}); }})')
      elif (r and matched and isinstance(result, dict) and any(k in result for k in ('pargs', 'value', 'type'))
            and any(k in result for k in ('set', 'moved', 'copied'))):
        # A played-back object, of the class `type` names (which may derive
        # from the one returned, as for an abstract one), built from `pargs`
        # or `value`, or with its default constructor.
        returned = f'replay::ObjectT<{r}>'
        obj = result.get('type', returned)
        if 'pargs' in result:
          built = {'type': obj, 'pargs': result['pargs']}
        elif 'value' in result:
          built = {'type': obj, 'value': result['value']}
        else:
          built = {'type': obj, 'pargs': []}
        values[f'{base}.val'] = (f'replay::object_value<{returned}, {obj}>("{base}.val", '
                                 f'+[]() -> replay::Plain<{obj}> {{ return {render(built)}; }})')
    if isinstance(result, dict):
      for j, chk in enumerate(result.get('check', [])):
        g = parse(full(chk['fn']))
        checked[g['id']] = g
        cbase = f'{base}k{j}'
        for n, a in enumerate(chk.get('pargs', [])):
          if is_value_form(a):
            add_value(f'{cbase}.a{n}', arg_type(g, n), a, True, False)
        result_values(chk.get('result'), g, cbase, False)

  def call_values(rec, f, base, matched):
    """The values a record or matched call writes: its arguments, out parameters, result and exception."""
    for i, a in enumerate(rec.get('pargs', [])):
      t = arg_type(f, i)
      if isinstance(a, dict) and 'set' in a:
        if 'value' in a:
          add_value(f'{base}.a{i}', t, written(a, 'value'), not matched, matched)
        if 'expected' in a:
          add_value(f'{base}.o{i}', t, written(a, 'expected'), matched, True, a.get('epsilon'), exact(a))
      elif is_value_form(a):
        add_value(f'{base}.a{i}', t, a, not matched, matched, a.get('epsilon') if isinstance(a, dict) else None)
      elif type_only(a) and not matched:  # Replay passes it: a value of its type, default-built
        add_value(f'{base}.a{i}', t, {'type': a['type'], 'value': []}, True, False)
    if 'exception' in rec:
      exceptions[f'{base}.exc'] = exception_entry(f'{base}.exc', rec['exception'], matched)
    elif 'result' in rec:
      result_values(rec['result'], f, base, matched)

  def parts(entry_, matched):
    """Copies and moves of one record or call: hook the type's constructors or assignments."""
    if matched:  # an argument copied or moved into a by-value parameter: hook that type's constructors
      params = parse(full(entry_['fn']))['params']
      for k, form in enumerate(entry_.get('pargs', [])):
        if isinstance(form, dict) and ('copied' in form or 'moved' in form) and k < len(params):
          t = params[k]
          transfers[f'ctor {t}'] = f'replay::copy_constructors<{t}>("{t}")'
    result = entry_.get('result')
    if not isinstance(result, dict):
      return
    if matched and ('copied' in result or 'moved' in result):
      f = parse(full(entry_['fn']))
      transfers[f['id']] = f'replay::assignments<{pointer(f)}>()'
    if matched and '.' in result.get('set', ''):  # a member initialised in place from the result
      member(result['set'], f'replay::RetOf<{pointer(parse(full(entry_["fn"])))}>')

  for k, rec in enumerate(records):
    f = parse(full(rec['fn']))
    if 'new_id' in f or 'new_array_id' in f:
      raise Invalid(f'{f.get("new_id", f.get("new_array_id"))}: a top-level record is a plain construction, '
                    'never a new expression')
    top[f['id']] = f
    if f['ctor'] and 'ctor' in rec:
      classes[rec['ctor']['set']] = f['cls']
    base = f'r{k}'
    result = rec.get('result')
    result_is_call = isinstance(result, dict) and 'fn' in result
    call_values({key: v for key, v in rec.items() if not (key == 'result' and result_is_call)}, f, base, False)
    if result_is_call and not implementation:  # the surface view takes that call's result as the value
      result_values(result.get('result'), f, base, False)
    for j, chk in enumerate(rec.get('check', [])):  # the record's own checks, after the call: r<k>Rk<j>
      g = parse(full(chk['fn']))
      checked[g['id']] = g
      cbase = f'{base}Rk{j}'
      for n, a in enumerate(chk.get('pargs', [])):
        if is_value_form(a):
          add_value(f'{cbase}.a{n}', arg_type(g, n), a, True, False)
      result_values(chk.get('result'), g, cbase, False)
    parts(rec, False)
    if not implementation:
      continue
    entries = list(rec.get('calls', []))
    if result_is_call:
      entries.append(result)
    for i, c in enumerate(entries):
      g = parse(full(c['fn']))
      h = hooked.setdefault(g['id'], dict(g, plain_named=False, new_named='', new_array_named=''))
      if 'new_id' in g:
        h['new_named'] = g['new_id']  # one hook serves every form of a constructor
      elif 'new_array_id' in g:
        h['new_array_named'] = g['new_array_id']
      else:
        h['plain_named'] = True
      call_values(c, g, f'{base}c{i}', True)
      parts(c, True)
      name = c.get('ctor', {}).get('set', '')
      if g['ctor'] and '.' in name:
        member(name, g['cls'])

  out = [f'// Generated by replay_gen.py from {recording.replace(chr(92), "/").split("/")[-1]} '
         f'for the {view} view; do not edit.',
         '#pragma once', '']
  for imp in config.get('imports', []):
    if not isinstance(imp, str) or not INCLUDE.match(imp):
      raise Invalid(f'imports: {imp!r} is not a single #include line')
    out.append(imp)
  out += ['', '#include <replay_detail.hpp>', '']
  init = config.get('init', {})
  if 'file' in init:
    raise Invalid('init.file is replaced by imports: list the file there')
  out.append(f'#define SETUP_CALL {init.get("setup") or "(void)0"}')
  out.append(f'#define TEARDOWN_CALL {init.get("teardown") or "(void)0"}')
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
  out += [f'        {v},' for v in values.values()]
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
  except (Invalid, ValueError, KeyError, IndexError, TypeError) as e:
    print(f'replay_gen: {e}', file=sys.stderr)
    return 2
  with open(output, 'w', encoding='utf-8') as fh:
    fh.write(text)
  return 0


if __name__ == '__main__':
  sys.exit(main())
