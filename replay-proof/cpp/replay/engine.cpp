// Replay's C++ engine for the proof (REPLAY.md): reads the recording, makes the
// top-level calls, matches intercepted calls (implementation view, built with
// REPLAY_INTERCEPT), plays back calls whose function raises the
// not-implemented signal, and writes the result.  The first failure writes the
// result and ends the process.
//
// Returned objects are bound with `set`, or copied or moved into a name, which
// the hooked copy and move assignment operators confirm; their `check` calls
// run once the object has reached its name (REPLAY.md "Returned objects").

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <stdexcept>

#if defined(__GNUC__) || defined(__clang__)
#include <cxxabi.h>
#endif

#include "replay_internal.h"

#ifdef REPLAY_INTERCEPT
#include "frida-gum.h"
#endif

namespace replay {

namespace {

#ifdef REPLAY_INTERCEPT
const bool kImplementation = true;
#else
const bool kImplementation = false;
#endif

struct Name {
  bool object = false;
  const void* ptr = nullptr;  // an object
  bool first_use = false;     // an object returned in registers: bound to the receiver of the first call on it
  Json value;                 // a value
  std::string cls;            // the object's class, for its dotted names
};

/** A result copied or moved into a name, waiting for the assignment that does it. */
struct Pending {
  bool active = false;
  bool move = false;
  std::string name;
  const void* target = nullptr;
  const void* source = nullptr;  // known when the call returned a reference
  const Json* form = nullptr;    // the result form, for its checks
  int call = -1;
  bool real = false;             // checks run only on a real call's result
};

struct State {
  Json config;
  std::vector<Json> records;
  std::map<std::string, std::string> table;  // symbol-table name -> full identifier
  std::map<std::string, const Entry*> entries;
  std::map<std::string, const Builder*> builders;
  std::map<std::string, const ExceptionEntry*> exceptions;
  const SymbolMap* map = nullptr;
  std::map<std::string, Name> names;
  std::vector<std::unique_ptr<SlotBase>> kept;
  std::vector<Env*> envs;
  int depth = 0;  // > 0 while an intercepted function's own code runs
  int top = -1;   // the running top-level record
  int check = -1; // the running check call, for a failure in it
  std::vector<const Json*> expected;
  size_t cursor = 0;
  int result_call = -1;
  Json result_value;
  std::vector<std::pair<std::string, std::string>> members;  // dotted names bound in this record, and how
  Pending pending;
  std::map<const void*, std::pair<bool, const void*>> constructions;  // copy/move constructed: target -> (move, source)
  long long verified = 0, played_back = 0, real_calls = 0;
  long long confirmed = 0, checks_run = 0, checks_skipped = 0;
  void* signal_where = nullptr;
  std::function<void()> teardown;
  bool in_init = false;  // Replay's own calls (init, checks, building): hooks pass them through
};

State& st() {
  static State s;
  return s;
}

std::string env(const char* name) {
  const char* v = std::getenv(name);
  if (!v) throw std::runtime_error(std::string(name) + " is not set");
  return v;
}

std::string full_id(const std::string& fn) {
  auto it = st().table.find(fn);
  return it == st().table.end() ? fn : it->second;
}

/** A type's name as the source writes it. */
std::string type_name(const std::type_info& type) {
#if defined(__GNUC__) || defined(__clang__)
  int status = 0;
  char* d = abi::__cxa_demangle(type.name(), nullptr, nullptr, &status);
  std::string out = status == 0 && d ? d : type.name();
  std::free(d);
  return out;
#else
  std::string out = type.name();
  for (const char* prefix : {"class ", "struct "})
    if (out.rfind(prefix, 0) == 0) out = out.substr(std::string(prefix).size());
  return out;
#endif
}

long long expected_interactions() {
  long long n = static_cast<long long>(st().records.size());
  if (kImplementation)
    for (const Json& r : st().records) n += static_cast<long long>(r["calls"].a.size()) + (r["result"].has("fn") ? 1 : 0);
  return n;
}

Json counts(const char* status) {
  State& s = st();
  Json r = Json::object();
  r.set("status", status)
      .set("verified", s.verified)
      .set("expected_interactions", expected_interactions())
      .set("played_back", s.played_back)
      .set("real_calls", s.real_calls)
      .set("confirmed", s.confirmed)
      .set("checks_run", s.checks_run)
      .set("checks_skipped", s.checks_skipped);
  return r;
}

void write(const Json& result) {
  std::ofstream out(env("REPLAY_RESULT"));
  out << result.dump() << "\n";
}

/** Runs `teardown` once, if any; returns "" or what it threw. */
std::string run_teardown() {
  State& s = st();
  if (!s.teardown) return "";
  auto teardown = std::move(s.teardown);
  s.teardown = nullptr;
  s.in_init = true;  // its calls go straight to the real code
  std::string error;
  try {
    teardown();
  } catch (const std::exception& e) {
    error = e.what();
  } catch (...) {
    error = "an exception that isn't a std::exception";
  }
  s.in_init = false;
  return error;
}

[[noreturn]] void fail(const std::string& reason, const std::string& message, const Json& call,
                       const Json* expected, const Json* actual, const Json& frames) {
  State& s = st();
  Json r = counts("FAIL");
  r.set("reason", reason).set("message", message);
  if (s.top >= 0) r.set("interaction", s.top + 1);
  if (call.kind != Json::Null) r.set("call", call);
  if (s.check >= 0) r.set("check", s.check);
  if (expected) r.set("expected", *expected);
  if (actual) r.set("actual", *actual);
  r.set("stack", frames);
  std::string teardown_error = run_teardown();
  if (!teardown_error.empty()) fail_error("teardown_failed", teardown_error);
  write(r);
  std::fflush(nullptr);
  std::_Exit(1);
}

Json label(int index) {
  return index == st().result_call ? Json("result") : Json(index + 1);
}

Name& lookup(const std::string& name) {
  auto it = st().names.find(name);
  if (it == st().names.end()) fail_error("invalid_recording", name + " is used before it is bound");
  return it->second;
}

/** Whether a form is a value written with `type` or `epsilon` (REPLAY.md "Values"). */
bool typed_form(const Json& form) {
  return form.kind == Json::Object && (form.has("type") || form.has("epsilon")) && !form.has("set") &&
         !form.has("get") && !form.has("copy") && !form.has("move");
}

/** The value a form's `key` (expected or value) stands for: NaN and the infinities written as strings. */
Json typed_value(const Json& form, const char* key) {
  const Json& v = form[key];
  std::string type = form["type"].s;
  if ((type == "double" || type == "float") && v.kind == Json::String) {
    if (v.s == "NaN") return Json::number(std::nan(""));
    if (v.s == "Infinity") return Json::number(HUGE_VAL);
    if (v.s == "-Infinity") return Json::number(-HUGE_VAL);
  }
  return v;
}

/** Exact comparison of a recorded value with an actual one; numbers compare as numbers. */
bool same_value(const Json& want, const Json& actual) {
  if (want.is_number() && actual.is_number()) {
    if (want.kind == Json::Double || actual.kind == Json::Double) {
      double w = want.as_double(), a = actual.as_double();
      return (std::isnan(w) && std::isnan(a)) || w == a;  // NaN only from a typed form
    }
    return want.i == actual.i;
  }
  if (want.kind == Json::Array && actual.kind == Json::Array) {
    if (want.a.size() != actual.a.size()) return false;
    for (size_t k = 0; k < want.a.size(); ++k)
      if (!same_value(want.a[k], actual.a[k])) return false;
    return true;
  }
  return want == actual;
}

/** Whether an actual value matches a form's `key` (expected or value): plain, typed, or within `epsilon`. */
bool matches(const Json& form, const Json& actual, const char* key) {
  if (!typed_form(form) && !(form.kind == Json::Object && form.has("set"))) return same_value(form, actual);
  if (!form.has(key)) return true;  // the type alone, which the signature fixes in C++
  if (form.has("epsilon"))
    return actual.is_number() && form[key].is_number() &&
           std::fabs(actual.as_double() - form[key].as_double()) <= form["epsilon"].as_double();
  return same_value(typed_value(form, key), actual);
}

/** Whether a matched call's actual argument matches its recorded form. */
bool argument_matches(const Json& form, const Json& actual) {
  if (form.has("get")) {
    const Name& n = lookup(form["get"].s);
    if (n.object) fail_error("invalid_recording", form["get"].s + " is an object; matched calls pass values only so far");
    return same_value(n.value, actual);
  }
  if (form.kind == Json::Object && form.has("set")) return matches(form, actual, "value");  // out or in/out
  return typed_form(form) ? matches(form, actual, "value") : same_value(form, actual);
}

/** The arguments Replay itself passes: values, or objects bound to names. */
Args call_args(const Json& forms) {
  Args out;
  for (const Json& f : forms.a) {
    Arg a;
    if (f.has("get")) {
      const Name& n = lookup(f["get"].s);
      if (n.object)
        a.object = const_cast<void*>(n.ptr);
      else
        a.value = n.value;
    } else if (f.has("copy") || f.has("move")) {  // a by-value object copied or moved from a bound one
      a.move = f.has("move");
      a.object = const_cast<void*>(lookup(f[a.move ? "move" : "copy"].s).ptr);
    } else if (f.has("set")) {  // out or in/out: starts as its value, or default-constructed
      if (f.has("value"))
        a.value = typed_value(f, "value");
      else
        a.out_only = true;
    } else if (typed_form(f)) {
      a.value = typed_value(f, "value");
    } else {
      a.value = f;
    }
    out.push_back(a);
  }
  return out;
}

void bind_value(const std::string& name, const Json& value) {
  Name n;
  n.value = value;
  st().names[name] = n;
}

void bind_object(const std::string& name, const void* ptr, const std::string& cls) {
  Name n;
  n.object = true;
  n.ptr = ptr;
  n.cls = cls;
  st().names[name] = n;
}

const Entry& entry_for(const std::string& fn) {
  auto it = st().entries.find(full_id(fn));
  if (it == st().entries.end())
    fail_error("unknown_name", fn + " (" + full_id(fn) + ") isn't in the generated map; rebuild after changing the recording");
  return *it->second;
}

const ExceptionEntry& exception_for(const Json& form) {
  std::string key = form.kind == Json::String ? form.s : full_id(form["fn"].s);
  auto it = st().exceptions.find(key);
  if (it == st().exceptions.end())
    fail_error("unknown_name", key + " isn't among the generated map's exceptions; rebuild after changing the recording");
  return *it->second;
}

Json result_json(const Ret& r) { return r.object ? Json("<object>") : r.value; }

void check_result(const Json* form, const Ret& actual, const Json& call);

/** A real result's `check` calls, on the object it returned or on its name (REPLAY.md "Returned objects"). */
void run_checks(const Json& form, const void* subject, const std::string& name, const Json& call) {
  State& s = st();
  int k = 0;
  for (const Json& chk : form["check"].a) {
    ++k;
    std::string obj_name = chk["obj"]["get"].s;
    const void* target = obj_name == name ? subject : lookup(obj_name).ptr;
    const Entry& e = entry_for(chk["fn"].s);
    Args args = call_args(chk.has("pargs") ? chk["pargs"] : Json::array());
    Ret got;
    std::string err, thrown;
    bool skipped = false;
    bool previous = s.in_init;
    s.in_init = true;  // checks aren't matched against the recording
    Env env;
    save_gum(&env);
    push_env(&env);
    if (setjmp(env.buf) == 0) {
      try {
        got = e.call(const_cast<void*>(target), args, err);
      } catch (const std::exception& ex) {
        thrown = ex.what();
      } catch (...) {
        thrown = "an exception that isn't a std::exception";
      }
      pop_env();
    } else {
      pop_env();
      restore_gum(&env);
      skipped = true;  // a check on a function not written yet: playback would only answer itself
    }
    s.in_init = previous;
    if (skipped) {
      ++s.checks_skipped;
      continue;
    }
    s.check = k;
    if (!err.empty()) fail_error("invalid_recording", "check " + std::to_string(k) + ": " + chk["fn"].s + ": " + err);
    if (!thrown.empty()) {
      Json a = Json::object();
      a.set("fn", e.id).set("exception", thrown);
      fail("unexpected_exception", "check " + std::to_string(k) + ": " + e.id + " threw: " + thrown, call, &chk, &a,
           Json::array());
    }
    ++s.checks_run;
    check_result(&chk["result"], got, call);
    s.check = -1;
  }
}

/** Check a real call's result against its result form; null form means unchecked. */
void check_result(const Json* form, const Ret& actual, const Json& call) {
  if (!form) return;  // no `result`: unchecked
  Json got = Json::object();
  got.set("result", result_json(actual));
  if (form->kind == Json::Null) {  // `null`: no value, or a null pointer
    if (actual.object || actual.value.kind != Json::Null)
      fail("result_mismatch", "expected null, got " + result_json(actual).dump(), call, form, &got, Json::array());
    return;
  }
  if (form->has("get")) {
    const Name& n = lookup((*form)["get"].s);
    bool same = n.object ? actual.object == n.ptr : (!actual.object && n.value == actual.value);
    if (!same)
      fail("result_mismatch", "expected the value bound to " + (*form)["get"].s + ", got " + result_json(actual).dump(),
           call, form, &got, Json::array());
    return;
  }
  if (form->has("set")) {
    if (actual.object) {
      bind_object((*form)["set"].s, actual.object, "");
      run_checks(*form, actual.object, (*form)["set"].s, call);
      return;
    }
    if (!matches(*form, actual.value, "expected"))
      fail("result_mismatch", "expected " + (*form)["expected"].dump() + ", got " + actual.value.dump(), call, form, &got,
           Json::array());
    bind_value((*form)["set"].s, actual.value);
    return;
  }
  if (form->has("copy") || form->has("move"))
    fail_error("invalid_recording", "a top-level call's result is Replay's own; it's bound with set, not copied or moved");
  if (actual.object || !matches(*form, actual.value, "expected"))
    fail("result_mismatch", "expected " + form->dump() + ", got " + result_json(actual).dump(), call, form, &got,
         Json::array());
}

/** What a played-back call answers with, for a value. */
Json played_back_value(const Json* form) {
  if (!form || form->kind == Json::Null) return Json();
  if (form->has("get")) return lookup((*form)["get"].s).value;
  if (form->has("set")) {
    Json v = typed_value(*form, "expected");
    bind_value((*form)["set"].s, v);
    return v;
  }
  if (typed_form(*form)) return typed_value(*form, "expected");
  return *form;
}

/** Binds a name to an object a hooked call returned by value: the caller's object, or at its first use. */
void bind_returned(const std::string& name, const void* slot) {
  if (slot) {
    bind_object(name, slot, "");
  } else {
    Name n;  // returned in registers: no address names it (REPLAY.md "C++ objects and constructors")
    n.object = true;
    n.first_use = true;
    st().names[name] = n;
  }
  if (name.find('.') != std::string::npos) st().members.push_back({name, "the call returned"});
}

/** The recorded form of out parameter `index` of the matched call `index` of this record, or nullptr. */
const Json* out_form_at(const Json& rec, std::size_t index) {
  const Json& pargs = rec["pargs"];
  if (index >= pargs.a.size()) return nullptr;
  const Json& f = pargs.a[index];
  return f.kind == Json::Object && f.has("set") ? &f : nullptr;
}

/** An out parameter's value after a real call: checked against `expected`, then bound to its name. */
void check_out(const Json& form, std::size_t index, const Json& actual, const Json& call, const Json& frames) {
  if (form.has("expected") && !matches(form, actual, "expected")) {
    Json got = Json::object();
    got.set("parameter", static_cast<int>(index + 1)).set("value", actual);
    fail("out_mismatch",
         "parameter " + std::to_string(index + 1) + ": expected " + form["expected"].dump() + ", got " + actual.dump(),
         call, &form, &got, frames);
  }
  bind_value(form["set"].s, actual);
}

[[noreturn]] void unconfirmed() {
  State& s = st();
  Pending p = s.pending;
  s.pending.active = false;
  Json want = Json::object();
  want.set(p.move ? "move" : "copy", p.name);
  fail(p.move ? "move_mismatch" : "copy_mismatch",
       p.name + " was never " + (p.move ? "moved" : "copied") + " into from what the call returned", label(p.call), &want,
       nullptr, Json::array());
}

/** A result copied or moved into a name (REPLAY.md "Names"): wait for the assignment that does it. */
void transfer(const CallState& call, const Json& form, const void* object, bool reference, bool trivial, bool real) {
  State& s = st();
  bool move = form.has("move");
  std::string name = form[move ? "move" : "copy"].s;
  const Name& target = lookup(name);
  if (!target.object) fail_error("invalid_recording", name + " isn't an object, so nothing can be copied or moved into it");
  if (trivial) {
    // Copied byte for byte, with no call to hook: the target ends up an
    // identical copy, so the checks run now, on the returned object.
    if (real) run_checks(form, object, name, label(call.index));
    return;
  }
  if (s.pending.active) unconfirmed();
  s.pending = Pending{true, move, name, target.ptr, reference ? object : nullptr, &form, call.index, real};
}

void check_exception(const Json& rec, const std::type_info& type, const std::string& what, const Json& call,
                     const Json& frames) {
  const ExceptionEntry& want = exception_for(rec["exception"]);
  Json actual = Json::object();
  actual.set("exception", type_name(type)).set("msg", what);
  if (type != *want.type)
    fail("exception_mismatch", "expected " + type_name(*want.type) + ", got " + type_name(type) + ": " + what, call,
         &rec["exception"], &actual, frames);
  if (rec.has("msg") && rec["msg"].s != what)
    fail("exception_mismatch", "expected the message \"" + rec["msg"].s + "\", got \"" + what + "\"", call, &rec["msg"],
         &actual, frames);
}

void on_signal(void* where) {
  State& s = st();
  s.signal_where = where;
  if (s.envs.empty()) {
    std::fputs("replay: the not-implemented signal reached no hook or harness\n", stderr);
    std::abort();
  }
  std::longjmp(s.envs.back()->buf, 1);
}

void run_record(int index) {
  State& s = st();
  const Json& rec = s.records[static_cast<size_t>(index)];
  s.top = index;
  s.expected.clear();
  s.result_call = -1;
  s.result_value = Json();
  s.cursor = 0;
  s.members.clear();
  s.constructions.clear();
  const Json& result_form = rec["result"];
  bool result_call = result_form.has("fn");
  if (kImplementation) {
    for (const Json& c : rec["calls"].a) s.expected.push_back(&c);
    if (result_call) {
      s.result_call = static_cast<int>(s.expected.size());
      s.expected.push_back(&result_form);
    }
  }
  const Entry& e = entry_for(rec["fn"].s);
  Args args = call_args(rec["pargs"]);
  Ret actual;
  void* obj = nullptr;
  std::string err;
  std::string thrown;
  const std::type_info* thrown_type = nullptr;
  Env env;
  save_gum(&env);
  push_env(&env);
  if (setjmp(env.buf) == 0) {
    try {
      if (e.ctor) {
        obj = e.construct(args, err);
      } else {
        const Name& target = lookup(rec["obj"]["get"].s);
        if (!target.object) fail_error("invalid_recording", rec["obj"]["get"].s + " isn't an object");
        actual = e.call(const_cast<void*>(target.ptr), args, err);
      }
    } catch (const std::exception& ex) {
      thrown = ex.what();
      thrown_type = &typeid(ex);
    } catch (...) {
      thrown = "an exception that isn't a std::exception";
    }
    pop_env();
    if (!thrown.empty() && !(rec.has("exception") && thrown_type)) {
      Json a = Json::object();
      a.set("fn", e.id).set("exception", thrown);
      fail("unexpected_exception", e.id + " threw: " + thrown, Json(), nullptr, &a, Json::array());
    }
  } else {
    pop_env();
    restore_gum(&env);
    // The signal's address is the return address of the call to
    // replay_not_implemented(). That call is [[noreturn]], so the compiler can
    // make it the function's last instruction, and its return address the
    // next function's first byte; one byte back lies inside the call itself.
    void* site = static_cast<char*>(s.signal_where) - 1;
    std::string fn = function_at(site);
    if (fn.empty()) fn = "?";
    Json a = Json::object();
    a.set("fn", fn);
    Json frames = Json::array();
    frames.push(frame_at(site));
    fail("not_implemented", fn + " is not implemented", Json(), nullptr, &a, frames);
  }
  if (!err.empty()) fail_error("invalid_recording", rec["fn"].s + ": " + err);
  if (s.cursor < s.expected.size()) {
    const Json& missing = *s.expected[s.cursor];
    fail("missing_call", full_id(missing["fn"].s) + " was never called", label(static_cast<int>(s.cursor)), &missing,
         nullptr, Json::array());
  }
  if (s.pending.active) unconfirmed();
  if (!thrown_type)
    for (size_t k = 0; k < actual.outs.size(); ++k)
      if (const Json* out = out_form_at(rec, k)) check_out(*out, k, actual.outs[k], Json(), Json::array());
  if (rec.has("exception")) {
    if (!thrown_type) {
      Json got = Json::object();
      got.set("result", result_json(actual));
      fail("missing_exception", e.id + " returned instead of throwing", Json(), &rec["exception"], &got, Json::array());
    }
    check_exception(rec, *thrown_type, thrown, Json(), Json::array());
  } else if (e.ctor) {
    bind_object(rec["ctor"]["set"].s, obj, e.cls);
  } else if (result_call) {
    if (kImplementation) {
      if (s.result_value != actual.value) {
        Json got = Json::object();
        got.set("result", result_json(actual));
        fail("result_mismatch", rec["fn"].s + " returned " + result_json(actual).dump() + ", not what " +
                                    full_id(result_form["fn"].s) + " returned",
             Json(), &result_form, &got, Json::array());
      }
    } else {
      check_result(result_form.has("result") ? &result_form["result"] : nullptr, actual, Json());
    }
  } else {
    check_result(rec.has("result") ? &result_form : nullptr, actual, Json());
  }
  for (const auto& bound : s.members) {
    const std::string& name = bound.first;
    size_t dot = name.find('.');
    std::string owner_name = name.substr(0, dot);
    const Name& owner = lookup(owner_name);
    std::string member = name.substr(dot + 1);
    const MemberEntry* m = nullptr;
    for (const MemberEntry& me : s.map->members)
      if (me.cls == owner.cls && me.member == member) m = &me;
    if (!m) fail_error("unknown_name", name + ": " + owner.cls + " has no member " + member + " in the generated map");
    Name& n = lookup(name);
    if (n.first_use) {  // returned in registers and not used yet: the member is where it went
      n.ptr = m->address(owner.ptr);
      n.first_use = false;
      continue;
    }
    if (m->address(owner.ptr) != n.ptr) {
      Json want = Json::object();
      want.set("member", name);
      fail("member_mismatch", name + " is not the object " + bound.second, Json(), &want, nullptr, Json::array());
    }
  }
  ++s.verified;
  s.top = -1;
}

/** Every name a record uses in this view must be in the generated map: ERROR otherwise. */
void check_names(const Json& rec) {
  entry_for(rec["fn"].s);
  if (rec.has("exception")) exception_for(rec["exception"]);
  const Json& result = rec["result"];
  for (const Json& chk : result["check"].a) entry_for(chk["fn"].s);
  if (!kImplementation) return;  // the surface view makes only the top-level calls
  for (const Json& c : rec["calls"].a) check_names(c);
  if (result.has("fn")) check_names(result);
}

}  // namespace

// ---- called by hooks and generated code ---------------------------------------------

void push_env(Env* e) { st().envs.push_back(e); }
void pop_env() { st().envs.pop_back(); }

#ifdef REPLAY_INTERCEPT
void save_gum(Env* e) { gum_interceptor_save(&e->gum_state); }
void restore_gum(Env* e) { gum_interceptor_restore(&e->gum_state); }
#else
void save_gum(Env*) {}
void restore_gum(Env*) {}
std::string install_hooks(const SymbolMap&) { return ""; }
Json caller_frames() { return Json::array(); }
#endif

bool passing() {
  const State& s = st();
  return s.depth > 0 || s.top < 0 || s.in_init;
}

Internal::Internal() : previous_(st().in_init) { st().in_init = true; }
Internal::~Internal() { st().in_init = previous_; }

void keep(std::unique_ptr<SlotBase> slot) { st().kept.push_back(std::move(slot)); }

[[noreturn]] void fail_error(const std::string& reason, const std::string& message) {
  Json r = Json::object();
  r.set("status", "ERROR").set("reason", reason).set("message", message);
  write(r);
  std::fflush(nullptr);
  std::_Exit(2);
}

CallState begin_call(const char* id, const void* self, const Json& args, bool ctor, const void* const* addrs) {
  State& s = st();
  if (s.depth > 0 || s.top < 0 || s.in_init) return CallState{};
  if (s.pending.active) unconfirmed();  // a copy or move must happen before the next call
  int index = static_cast<int>(s.cursor);
  Json actual = Json::object();
  actual.set("fn", id).set("pargs", args);
  if (s.cursor >= s.expected.size())
    fail("unexpected_call", std::string(id) + " was called, but the recording expects no further call in this record",
         label(index), nullptr, &actual, caller_frames());
  const Json& exp = *s.expected[s.cursor];
  if (full_id(exp["fn"].s) != id)
    fail("call_mismatch", "expected " + full_id(exp["fn"].s) + ", got " + id, label(index), &exp, &actual,
         caller_frames());
  if (!ctor) {
    Name& want = lookup(exp["obj"]["get"].s);
    if (want.object && want.first_use) {  // returned in registers: the first call on it says where it is
      want.ptr = self;
      want.first_use = false;
    } else if (!want.object || want.ptr != self) {
      fail("receiver_mismatch", std::string(id) + " was called on another object", label(index), &exp, &actual,
           caller_frames());
    }
  }
  const Json& want_args = exp["pargs"];
  bool same = want_args.a.size() == args.a.size();
  for (size_t k = 0; same && k < want_args.a.size(); ++k) {
    const Json& form = want_args.a[k];
    const void* addr = addrs ? addrs[k] : nullptr;
    if (form.has("copy") || form.has("move")) {  // the parameter must have been copied or moved from the name
      bool move = form.has("move");
      std::string name = form[move ? "move" : "copy"].s;
      const void* from = lookup(name).ptr;
      auto it = addr ? s.constructions.find(addr) : s.constructions.end();
      if (it == s.constructions.end() || it->second.first != move || it->second.second != from) {
        std::string what = it == s.constructions.end() ? "isn't a copy or a move of anything"
                           : it->second.second != from ? "was made from another object"
                           : it->second.first          ? "was moved"
                                                       : "was copied";
        Json want = Json::object();
        want.set(move ? "move" : "copy", name);
        fail(move ? "move_mismatch" : "copy_mismatch",
             std::string(id) + ": argument " + std::to_string(k + 1) + " " + what + ", but the recording declares a " +
                 (move ? "move" : "copy") + " of " + name,
             label(index), &want, &actual, caller_frames());
      }
      ++s.confirmed;
    } else if (form.has("get") && lookup(form["get"].s).object) {  // an object: by identity
      same = addr == lookup(form["get"].s).ptr;
    } else {
      same = argument_matches(form, args.a[k]);
    }
  }
  if (!same) {
    Json want = Json::object();
    want.set("fn", full_id(exp["fn"].s)).set("pargs", want_args);
    fail("argument_mismatch", std::string(id) + " expected " + want_args.dump() + ", got " + args.dump(), label(index),
         &want, &actual, caller_frames());
  }
  s.constructions.clear();
  ++s.cursor;
  ++s.depth;
  return CallState{false, index};
}

void end_real(const CallState& call, const Ret& result, const void* self) {
  State& s = st();
  --s.depth;
  ++s.real_calls;
  const Json& exp = *s.expected[static_cast<size_t>(call.index)];
  if (exp.has("exception")) {
    Json got = Json::object();
    got.set("result", result_json(result));
    fail("missing_exception", full_id(exp["fn"].s) + " returned instead of throwing", label(call.index),
         &exp["exception"], &got, caller_frames());
  }
  if (exp.has("ctor")) {
    std::string name = exp["ctor"]["set"].s;
    bind_object(name, self, entry_for(exp["fn"].s).cls);
    if (name.find('.') != std::string::npos) s.members.push_back({name, "its constructor built"});
  } else {
    const Json* form = exp.has("result") ? &exp["result"] : nullptr;
    if (form && (form->has("copy") || form->has("move"))) {
      transfer(call, *form, result.object, result.reference, result.trivial, true);
    } else if (form && form->has("set") && result.object && !result.reference) {
      // By value: the name is the caller's object; checks run on the hook's copy of the result, its equal.
      bind_returned((*form)["set"].s, result.slot);
      run_checks(*form, result.object, (*form)["set"].s, label(call.index));
    } else {
      check_result(form, result, label(call.index));
    }
  }
  if (call.index == s.result_call) s.result_value = result.value;
  ++s.verified;
}

void end_real_exception(const CallState& call, const char* id, const std::type_info& type, const char* what) {
  State& s = st();
  const Json& exp = *s.expected[static_cast<size_t>(call.index)];
  if (!exp.has("exception")) unexpected_exception(call, id, what);
  --s.depth;
  check_exception(exp, type, what, label(call.index), caller_frames());
  ++s.real_calls;
  ++s.verified;
}

[[noreturn]] void unexpected_exception(const CallState& call, const char* id, const std::string& what) {
  State& s = st();
  const Json& exp = *s.expected[static_cast<size_t>(call.index)];
  Json a = Json::object();
  a.set("fn", id).set("exception", what);
  fail("unexpected_exception", std::string(id) + " threw: " + what, label(call.index), &exp, &a, caller_frames());
}

const Json& end_played_back(const CallState& call) {
  State& s = st();
  --s.depth;
  ++s.played_back;
  ++s.verified;
  const Json& exp = *s.expected[static_cast<size_t>(call.index)];
  if (exp.has("exception")) {
    // REPLAY.md "Played-back exceptions": built with the recorded constructor
    // call, or with the default constructor for a type; thrown from the hook
    // to the code under test.
    const ExceptionEntry& e = exception_for(exp["exception"]);
    const Json& form = exp["exception"];
    Args args = form.kind == Json::Object ? call_args(form.has("pargs") ? form["pargs"] : Json::array()) : Args{};
    std::string err;
    {
      Internal internal;
      e.raise(args, err);
    }
    fail_error("invalid_recording", full_id(exp["fn"].s) + ": the played-back " + e.name + " " + err);
  }
  static const Json none;
  return exp.has("result") ? exp["result"] : none;
}

Json played_value(const CallState& call, const Json& form) {
  Json v = played_back_value(&form);
  if (call.index == st().result_call) st().result_value = v;
  return v;
}

void played_object(const CallState& call, const Json& form, const void* object, bool reference, bool trivial,
                   const void* slot) {
  if (form.has("copy") || form.has("move")) {
    transfer(call, form, object, reference, trivial, false);
    return;
  }
  if (form.has("set")) {
    if (reference)
      bind_object(form["set"].s, object, "");
    else
      bind_returned(form["set"].s, slot);
  }
}

const Json* out_form(const CallState& call, std::size_t index) {
  return out_form_at(*st().expected[static_cast<size_t>(call.index)], index);
}

void out_real(const CallState& call, std::size_t index, const Json& actual) {
  check_out(*out_form(call, index), index, actual, label(call.index), caller_frames());
}

Json out_played(const CallState& call, std::size_t index) {
  const Json& form = *out_form(call, index);
  Json v = typed_value(form, "expected");
  bind_value(form["set"].s, v);
  return v;
}

void constructed(bool move, const void* target, const void* source) {
  State& s = st();
  if (s.in_init || s.depth > 0 || s.top < 0) return;  // only the code under test's own, at its level
  s.constructions[target] = {move, source};
}

void assigned(bool move, const void* target, const void* source) {
  State& s = st();
  if (s.in_init || !s.pending.active || target != s.pending.target) return;
  Pending p = s.pending;
  s.pending.active = false;
  bool other_source = p.source && source != p.source;
  if (move != p.move || other_source) {
    Json want = Json::object();
    want.set(p.move ? "move" : "copy", p.name);
    Json actual = Json::object();
    actual.set("assignment", move ? "move" : "copy").set("from_returned_object", Json::boolean(!other_source));
    fail(p.move ? "move_mismatch" : "copy_mismatch",
         p.name + " was " + (move ? "moved" : "copied") + " into" + (other_source ? " from another object" : "") +
             ", but the recording declares a " + (p.move ? "move" : "copy") + " of what the call returned",
         label(p.call), &want, &actual, caller_frames());
  }
  ++s.confirmed;
  if (p.real) run_checks(*p.form, target, p.name, label(p.call));
}

void build(void* storage, const std::type_info& type, const Json& form, const char* id,
           void (*fallback)(void* storage, const char* id)) {
  Internal internal;  // Replay's own construction: a hooked constructor passes it through
  if (!form.has("value")) {
    fallback(storage, id);
    return;
  }
  const Json& value = form["value"];
  auto it = st().builders.find(full_id(value["fn"].s));
  if (it == st().builders.end())
    fail_error("unknown_name", value["fn"].s + " isn't among the generated map's constructors for values");
  if (*it->second->type != type)
    fail_error("invalid_recording", std::string(id) + ": its value constructs a " + type_name(*it->second->type) +
                                        ", but it returns a " + type_name(type));
  std::string err;
  if (!it->second->build(storage, call_args(value.has("pargs") ? value["pargs"] : Json::array()), err))
    fail_error("invalid_recording", std::string(id) + ": value " + value["fn"].s + ": " + err);
}

}  // namespace replay

Replay::Replay(std::function<void()> setup, std::function<void()> teardown, const replay::SymbolMap& map) {
  using namespace replay;
  State& s = st();
  s.map = &map;
  try {
    std::ifstream in(env("REPLAY_RECORDING"));
    if (!in) throw std::runtime_error("cannot open REPLAY_RECORDING");
    std::string line;
    bool first = true;
    for (int number = 1; std::getline(in, line); ++number) {
      if (!line.empty() && line.back() == '\r') line.pop_back();
      if (line.find_first_not_of(" \t") == std::string::npos) continue;
      Json rec;
      try {
        rec = Json::parse(line);
      } catch (const std::exception& e) {
        throw std::runtime_error("recording line " + std::to_string(number) + ": " + e.what());
      }
      if (first) {
        s.config = rec;
        first = false;
      } else {
        s.records.push_back(rec);
      }
    }
  } catch (const std::exception& e) {
    fail_error("invalid_recording", e.what());
  }
  for (const auto& kv : s.config["symbol-table"].o) s.table[kv.first] = kv.second.s;
  for (const Entry& e : map.entries) {
    if (e.id.find('(') == std::string::npos) continue;  // an assignment hook: no identifier of its own
    s.entries[e.id] = &e;
    if (!e.new_id.empty()) s.entries[e.new_id] = &e;
    if (e.target && !e.ctor) name_function(e.target, e.id);
  }
  for (const Builder& b : map.builders) s.builders[b.id] = &b;
  for (const ExceptionEntry& x : map.exceptions) s.exceptions[x.name] = &x;
  for (const Json& rec : s.records) check_names(rec);
  replay_handler = on_signal;
  std::string failures = install_hooks(map);
  if (!failures.empty()) fail_error("hook_install_failed", failures);

  s.in_init = true;
  try {
    setup();
  } catch (const std::exception& e) {
    fail_error("setup_failed", e.what());
  }
  s.in_init = false;
  s.teardown = std::move(teardown);
  for (size_t k = 0; k < s.records.size(); ++k) run_record(static_cast<int>(k));
  std::string teardown_error = run_teardown();
  if (!teardown_error.empty()) fail_error("teardown_failed", teardown_error);
  write(counts("PASS"));
  status_ = 0;
}
