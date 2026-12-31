// Replay's C++ engine for the proof (REPLAY.md): reads the recording, makes the
// top-level calls, matches intercepted calls (implementation view, built with
// REPLAY_INTERCEPT), plays back calls whose function raises the
// not-implemented signal, and writes the result.  The first failure writes the
// result and ends the process.
//
// Every value the recording writes is made or checked by code the generated
// header holds, found by the value's place in the recording: "r3" is the
// fourth top-level record, "r3c1" its second matched call, "r3k0" the first
// check on its result, and ".a2", ".o2", ".res", ".val" and ".exc" a value
// passed in, an out parameter's value, a result, a played-back object and an
// exception.  A value bound to a name is kept as a typed copy.
//
// Returned objects are bound with `set`, or copied or moved into a name, which
// the hooked copy and move assignment operators confirm; their `check` calls
// run once the object has reached its name (REPLAY.md "Returned objects").

#include <cstdio>
#include <cstdlib>
#include <cstring>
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
  std::shared_ptr<const TypedValue> value;  // a value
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
  std::string path;              // where the result is, for its checks' values
};

struct State {
  Json config;
  std::vector<Json> records;
  std::map<std::string, std::string> table;  // symbol-table name -> full identifier
  std::map<std::string, const Entry*> entries;
  std::map<std::string, const ValueEntry*> values;
  std::map<std::string, const ExceptionEntry*> exceptions;
  const SymbolMap* map = nullptr;
  std::map<std::string, Name> names;
  std::vector<std::unique_ptr<SlotBase>> kept;
  std::vector<Env*> envs;
  int depth = 0;  // > 0 while an intercepted function's own code runs
  int top = -1;   // the running top-level record
  int check = -1; // the running check call, for a failure in it
  int compare = -1;  // the call of a compare list a value failed, for the report
  std::vector<const Json*> expected;
  size_t cursor = 0;
  int result_call = -1;
  std::shared_ptr<const TypedValue> result_value;  // what the result written as a call returned
  Json result_json;
  std::vector<std::pair<std::string, std::string>> members;  // dotted names bound in this record, and how
  Pending pending;
  std::map<const void*, std::pair<bool, const void*>> constructions;  // copy/move constructed: target -> (move, source)
  long long verified = 0, played_back = 0, real_calls = 0;
  long long confirmed = 0, checks_run = 0, checks_skipped = 0;
  void* signal_where = nullptr;
  std::function<void()> teardown;
  bool in_init = false;  // Replay's own calls (init, checks, building): hooks pass them through
  // The top-level call Replay is making, while it runs: its function's hook,
  // if it has one, passes that one call through, since it isn't the code
  // under test's, and the calls made inside it are matched as usual. A
  // constructor can reach two hooks for one construction: on macOS Clang
  // doesn't make the complete-object constructor (Itanium's C1) an alias of
  // the base-object one (C2) but calls it, so a constructor hook on the same
  // object passes too.
  const char* own_call = nullptr;
  bool own_seen = false;          // its hook has passed it through
  const void* own_self = nullptr; // the object it was called on, or is building
  // The copies a top-level {"copied": name} argument made, by name: the code
  // under test calls its copy, which the recording lists under the name.
  std::map<std::string, const void*> copy_aliases;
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

/** Where a value is in the recording: record `top`, or its matched call `call`. */
std::string path_of(int top, int call) {
  return "r" + std::to_string(top) + (call < 0 ? "" : "c" + std::to_string(call));
}

std::string at(const std::string& base, const char* what, size_t index) { return base + what + std::to_string(index); }

/** Removes every `note`: free text Replay ignores (REPLAY.md "JSONL recording format"). */
void strip_notes(Json& j) {
  if (j.kind == Json::Object) {
    j.o.erase("note");
    for (auto& kv : j.o) strip_notes(kv.second);
  } else if (j.kind == Json::Array) {
    for (Json& e : j.a) strip_notes(e);
  }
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

/** Writes the result, with the calibration this view was built with: its fingerprint, toolchain and choices. */
void write(const Json& result) {
  Json r = result;
  r.set("calibration", Json::parse(REPLAY_CALIBRATION_SUMMARY));
  std::ofstream out(env("REPLAY_RESULT"));
  out << r.dump() << "\n";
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
  } catch (...) {
    error = describe(std::current_exception());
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
  if (s.compare >= 0) r.set("compare", s.compare);
  if (expected) r.set("expected", *expected);
  if (actual) r.set("actual", *actual);
  r.set("stack", frames);
  write(r);  // no teardown after a FAIL, as after an ERROR (REPLAY.md, `init`)
  std::fflush(nullptr);
  std::_Exit(1);
}

/**
 * FAIL not_implemented, for the function that raised the signal at `where`:
 * the return address of its call to replay_not_implemented(). That call is
 * [[noreturn]], so the compiler can make it the function's last instruction,
 * and its return address the next function's first byte; one byte back lies
 * inside the call itself.
 */
[[noreturn]] void not_implemented_failure(void* where) {
  void* site = static_cast<char*>(where) - 1;
  std::string fn = function_at(site);
  if (fn.empty()) fn = "?";
  Json a = Json::object();
  a.set("fn", fn);
  Json frames = Json::array();
  frames.push(frame_at(site));
  fail("not_implemented", fn + " is not implemented", Json(), nullptr, &a, frames);
}

Json label(int index) {
  return index == st().result_call ? Json("result") : Json(index + 1);
}

Name& lookup(const std::string& name) {
  auto it = st().names.find(name);
  if (it == st().names.end()) fail_error("invalid_recording", name + " is used before it is bound");
  return it->second;
}

/**
 * Whether a form is a value the generated code makes or checks, as
 * replay_gen.py decides: a plain JSON value (null is `nullptr`), a typed
 * form with a value, an `epsilon` or `compare` form, or a `symbol`.
 */
bool value_form(const Json& form) {
  if (form.kind != Json::Object) return true;  // a literal, null among them, or an array
  for (const char* key : {"set", "get", "copied", "moved", "fn", "obj"})
    if (form.has(key)) return false;
  if (form.has("type") || form.has("epsilon"))
    return form.has("value") || form.has("expected") || form.has("pargs");
  return true;  // an object: key-value pairs
}

/**
 * A set form that also writes the value it must have, in `expected`. (A set
 * with `pargs` or `value` instead builds a played-back object.)
 */
bool set_with_value(const Json& form) {
  return form.kind == Json::Object && form.has("set") && form.has("expected");
}

const ValueEntry* value_at(const std::string& path) {
  auto it = st().values.find(path);
  if (it == st().values.end())
    fail_error("unknown_name", path + ": the generated map has no value here; rebuild after changing the recording");
  return it->second;
}

/**
 * Runs one of Replay's own comparisons, which may call the code. A comparator
 * can't be played back, since nothing records its answer, so one that raises
 * the not-implemented signal is a FAIL, as at the surface (REPLAY.md "Values").
 */
template <class F>
bool own_comparison(F&& compare) {
  State& s = st();
  s.compare = -1;
  bool previous = s.in_init;
  s.in_init = true;  // a hooked comparator goes straight to the real code
  bool same = false;
  Env env;
  save_gum(&env);
  push_env(&env);
  if (REPLAY_SETJMP(env) == 0) {
    same = compare();
    pop_env();
    s.in_init = previous;
    return same;
  }
  pop_env();
  restore_gum(&env);
  s.in_init = previous;
  not_implemented_failure(s.signal_where);
}

/** Whether the value at `path` equals the actual one at `addr`, by the generated code. */
bool value_equals(const std::string& path, const void* addr) {
  const ValueEntry* e = value_at(path);
  if (!e->equal) fail_error("invalid_recording", path + ": the generated map can't check the value here");
  if (!addr) return false;
  return own_comparison([&] { return e->equal(addr); });
}

/**
 * Before a played-back value goes to the code under test: it must pass its
 * form's own `compare`, or the recording contradicts itself (REPLAY.md
 * "Values"). A real value is checked by the `compare` itself.
 */
void self_check(const ValueEntry& e) {
  if (!e.self) return;
  State& s = st();
  if (!own_comparison([&] { return e.self(); })) {
    std::string message = e.path + ": the recording's own value fails its compare";
    if (s.compare >= 0) message += " (call " + std::to_string(s.compare) + " of the list)";
    fail_error("invalid_recording", message);
  }
}

void bind_value(const std::string& name, std::shared_ptr<const TypedValue> value) {
  Name n;
  n.value = std::move(value);
  st().names[name] = n;
}

/**
 * The value a name stands for when its `set` has an exact `expected` at
 * `path`: the recorded one, which equals the value returned, so nothing of
 * the run's is copied (REPLAY.md "Names"). Null otherwise, as for a value a
 * `compare` or `epsilon` checks, where the name is the run's own value.
 */
std::shared_ptr<const TypedValue> recorded_value(const std::string& path) {
  auto it = st().values.find(path);
  if (it == st().values.end() || !it->second->recorded) return nullptr;
  return it->second->recorded();
}

void bind_object(const std::string& name, const void* ptr, const std::string& cls) {
  Name n;
  n.object = true;
  n.ptr = ptr;
  n.cls = cls;
  st().names[name] = n;
}

/** Whether a bound value equals an actual one: by the type's equality, or failing that by their JSON. */
bool bound_equals(const Name& n, const void* addr, const std::type_info* type, const Json& json) {
  if (!n.value) return false;
  if (n.value->equal && addr && type && *type == *n.value->type)
    return n.value->equal(n.value->data.get(), addr);
  return n.value->json == json;
}

const Entry& entry_for(const std::string& fn) {
  auto it = st().entries.find(full_id(fn));
  if (it == st().entries.end())
    fail_error("unknown_name", fn + " (" + full_id(fn) + ") isn't in the generated map; rebuild after changing the recording");
  return *it->second;
}

const ExceptionEntry& exception_at(const std::string& path) {
  auto it = st().exceptions.find(path);
  if (it == st().exceptions.end())
    fail_error("unknown_name", path + ": the generated map has no exception here; rebuild after changing the recording");
  return *it->second;
}

/** A result for a report: its JSON, or, for an object or a value Replay can't write, {"type": its type}. */
Json result_json(const Ret& r) {
  if (!r.object) return r.value;
  return r.type ? Json::object().set("type", type_name(*r.type)) : Json("<object>");
}

/** The arguments Replay itself passes: values it makes, bound values or objects, copies and moves. */
Args call_args(const Json& forms, const std::string& base) {
  Args out;
  size_t k = 0;
  for (const Json& f : forms.a) {
    Arg a;
    if (f.has("get")) {
      const Name& n = lookup(f["get"].s);
      if (n.object)
        a.object = const_cast<void*>(n.ptr);
      else
        a.typed = n.value;
    } else if (f.has("copied") || f.has("moved")) {  // a by-value object copied or moved from a bound one
      a.source = true;
      a.move = f.has("moved");
      a.object = const_cast<void*>(lookup(f[a.move ? "moved" : "copied"].s).ptr);
    } else if (f.has("set")) {  // out or in/out: starts as its value, or default-constructed
      if (f.has("value"))
        a.value = value_at(at(base, ".a", k));
      else
        a.out_only = true;
    } else if (value_form(f) || f.has("type")) {  // a value, or a type alone, which replay_gen.py builds as T{}
      a.value = value_at(at(base, ".a", k));
    } else {
      fail_error("invalid_recording", "argument " + std::to_string(k + 1) + ": " + f.dump() + " isn't a value Replay can pass");
    }
    out.push_back(a);
    ++k;
  }
  return out;
}

void check_result(const Json* form, const Ret& actual, const Json& call, const std::string& base);

/**
 * `check` calls: a real result's, on the object it returned or on its name
 * (REPLAY.md "Returned objects"), or a record's own, on any bound name, with
 * no `subject`.
 */
void run_checks(const Json& form, const void* subject, const std::string& name, const Json& call,
                const std::string& base) {
  State& s = st();
  // The controller's second run, without check calls, shows whether one of
  // them changed what the code under test sees (REPLAY.md "Returned objects").
  const char* checks = std::getenv("REPLAY_CHECKS");
  if (checks && std::strcmp(checks, "0") == 0) return;
  size_t k = 0;
  for (const Json& chk : form["check"].a) {
    std::string path = at(base, "k", k++);
    std::string obj_name = chk["obj"]["get"].s;
    const void* target = obj_name == name ? subject : lookup(obj_name).ptr;
    const Entry& e = entry_for(chk["fn"].s);
    Args args = call_args(chk.has("pargs") ? chk["pargs"] : Json::array(), path);
    Ret got;
    std::string err, thrown;
    bool skipped = false;
    bool previous = s.in_init;
    s.in_init = true;  // checks aren't matched against the recording
    Env env;
    save_gum(&env);
    push_env(&env);
    if (REPLAY_SETJMP(env) == 0) {
      try {
        got = e.call(const_cast<void*>(target), args, err);
      } catch (...) {
        thrown = describe(std::current_exception());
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
    s.check = static_cast<int>(k);
    if (!err.empty()) fail_error("invalid_recording", "check " + std::to_string(k) + ": " + chk["fn"].s + ": " + err);
    if (!thrown.empty()) {
      Json a = Json::object();
      a.set("fn", e.id).set("exception", thrown);
      fail("unexpected_exception", "check " + std::to_string(k) + ": " + e.id + " threw: " + thrown, call, &chk, &a,
           Json::array());
    }
    ++s.checks_run;
    check_result(&chk["result"], got, call, path);
    s.check = -1;
  }
}

/** Check a real call's result against its result form; null form means unchecked. */
void check_result(const Json* form, const Ret& actual, const Json& call, const std::string& base) {
  if (!form) return;  // no `result`: unchecked
  Json got = Json::object();
  got.set("result", result_json(actual));
  std::string path = base + ".res";
  if (form->has("get")) {
    const Name& n = lookup((*form)["get"].s);
    bool same = n.object ? actual.object == n.ptr : bound_equals(n, actual.addr, actual.vtype, actual.value);
    if (!same)
      fail("result_mismatch", "expected the value bound to " + (*form)["get"].s + ", got " + result_json(actual).dump(),
           call, form, &got, Json::array());
    return;
  }
  if (form->has("set")) {
    std::string name = (*form)["set"].s;
    if (set_with_value(*form)) {  // a value it must have
      if (!value_equals(path, actual.addr))
        fail("result_mismatch", "expected " + (*form)["expected"].dump() + ", got " + actual.value.dump(), call, form,
             &got, Json::array());
      std::shared_ptr<const TypedValue> recorded = recorded_value(path);
      bind_value(name, recorded ? recorded : actual.copy ? actual.copy(actual.addr) : nullptr);
      return;
    }
    if (actual.object) {
      bind_object(name, actual.object, "");
      run_checks(*form, actual.object, name, call, base);
      return;
    }
    bind_value(name, actual.copy ? actual.copy(actual.addr) : nullptr);
    return;
  }
  if (form->has("copied") || form->has("moved"))
    fail_error("invalid_recording", "a top-level call's result is Replay's own; it's bound with set, not copied or moved");
  if (!value_form(*form)) return;  // a type alone, which the signature fixes in C++
  if (!value_equals(path, actual.addr))
    fail("result_mismatch", "expected " + form->dump() + ", got " + result_json(actual).dump(), call, form, &got,
         Json::array());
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
void check_out(const Json& form, std::size_t index, const View& actual, const Json& call, const Json& frames,
               const std::string& base) {
  Json json = actual.copy && actual.addr ? actual.copy(actual.addr)->json : Json();
  if (form.has("expected") && !value_equals(at(base, ".o", index), actual.addr)) {
    Json got = Json::object();
    got.set("parameter", static_cast<int>(index + 1)).set("value", json);
    fail("out_mismatch",
         "parameter " + std::to_string(index + 1) + ": expected " + form["expected"].dump() + ", got " + json.dump(),
         call, &form, &got, frames);
  }
  std::shared_ptr<const TypedValue> recorded = form.has("expected") ? recorded_value(at(base, ".o", index)) : nullptr;
  bind_value(form["set"].s, recorded ? recorded : actual.copy && actual.addr ? actual.copy(actual.addr) : nullptr);
}

[[noreturn]] void unconfirmed() {
  State& s = st();
  Pending p = s.pending;
  s.pending.active = false;
  Json want = Json::object();
  want.set(p.move ? "moved" : "copied", p.name);
  fail(p.move ? "move_mismatch" : "copy_mismatch",
       p.name + " was never " + (p.move ? "moved" : "copied") + " into from what the call returned", label(p.call), &want,
       nullptr, Json::array());
}

/** A result copied or moved into a name (REPLAY.md "Names"): wait for the assignment that does it. */
void transfer(const CallState& call, const Json& form, const void* object, bool reference, bool trivial, bool real) {
  State& s = st();
  bool move = form.has("moved");
  std::string name = form[move ? "moved" : "copied"].s;
  const Name& target = lookup(name);
  if (!target.object) fail_error("invalid_recording", name + " isn't an object, so nothing can be copied or moved into it");
  std::string path = path_of(s.top, call.index);
  if (trivial) {
    // Copied byte for byte, with no call to hook: the target ends up an
    // identical copy, so the checks run now, on the returned object.
    if (real) run_checks(form, object, name, label(call.index), path);
    return;
  }
  if (s.pending.active) unconfirmed();
  s.pending = Pending{true, move, name, target.ptr, reference ? object : nullptr, &form, call.index, real, path};
}

/** A real exception against the one the recording expects at `path`: the same type exactly, and its message. */
void check_exception(const Json& rec, const std::string& path, std::exception_ptr e, const Json& call,
                     const Json& frames) {
  const ExceptionEntry& want = exception_at(path);
  std::string what;
  int match = want.match(e, &what);
  Json actual = Json::object();
  actual.set("exception", match ? want.name : describe(e));
  if (match) actual.set("msg", what);
  if (match != 1)
    fail("exception_mismatch",
         "expected " + want.name + ", got " + (match == 2 ? "a subclass of it" : describe(e)), call,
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
  // Back to this thread's newest mark. In concurrent code that waits for the
  // threads it starts (REPLAY.md "Behavioural boundaries"), a thread's signal
  // comes back on that thread, to a hook there. A thread with no mark of its
  // own, one the code under test started, has nowhere to come back to: the
  // signal reached it from no hook, as it would reach the harness from a
  // skeleton at the surface, so it's the run's FAIL.
  Env* mark = nullptr;
  for (auto it = s.envs.rbegin(); it != s.envs.rend() && !mark; ++it)
    if ((*it)->thread == std::this_thread::get_id()) mark = *it;
  if (!mark) not_implemented_failure(where);
  // Back to that mark, the way calibration chose for this view: the first it
  // found to return there without running a destructor of a frame it leaves,
  // such as a skeleton's by-value argument (REPLAY.md "C++ objects and
  // constructors", the not-implemented signal). MSVC's longjmp unwinds, as
  // Microsoft documents, and on arm64 it always calls RtlUnwind
  // (probes/msvc-arm64), so on Windows it's RtlRestoreContext.
#if REPLAY_JUMP_RESTORE
  jump_restore(*mark);
#else
  jump_longjmp(*mark);
#endif
}

void run_record(int index) {
  State& s = st();
  const Json& rec = s.records[static_cast<size_t>(index)];
  std::string base = path_of(index, -1);
  s.top = index;
  s.expected.clear();
  s.result_call = -1;
  s.result_value = nullptr;
  s.result_json = Json();
  s.cursor = 0;
  s.members.clear();
  s.constructions.clear();
  s.copy_aliases.clear();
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
  Args args = call_args(rec["pargs"], base);
  Ret actual;
  void* obj = nullptr;
  std::string err;
  std::exception_ptr thrown;
  Env env;
  save_gum(&env);
  push_env(&env);
  if (REPLAY_SETJMP(env) == 0) {
    s.own_call = e.id.c_str();
    s.own_seen = false;
    s.own_self = nullptr;
    try {
      if (e.ctor) {
        obj = e.construct(args, err);
      } else if (e.free) {  // a free function or a static member: no `obj`
        if (rec.has("obj")) fail_error("invalid_recording", rec["fn"].s + " is a free function: it takes no obj");
        actual = e.call(nullptr, args, err);
      } else {
        if (!rec.has("obj")) fail_error("invalid_recording", rec["fn"].s + " is a member function: it needs an obj");
        const Name& target = lookup(rec["obj"]["get"].s);
        if (!target.object) fail_error("invalid_recording", rec["obj"]["get"].s + " isn't an object");
        actual = e.call(const_cast<void*>(target.ptr), args, err);
      }
    } catch (...) {
      thrown = std::current_exception();
    }
    s.own_call = nullptr;
    pop_env();
    if (thrown && !rec.has("exception")) {
      Json a = Json::object();
      a.set("fn", e.id).set("exception", describe(thrown));
      fail("unexpected_exception", e.id + " threw: " + describe(thrown), Json(), nullptr, &a, Json::array());
    }
  } else {
    s.own_call = nullptr;
    pop_env();
    restore_gum(&env);
    not_implemented_failure(s.signal_where);
  }
  if (!err.empty()) fail_error("invalid_recording", rec["fn"].s + ": " + err);
  if (s.cursor < s.expected.size()) {
    const Json& missing = *s.expected[s.cursor];
    fail("missing_call", full_id(missing["fn"].s) + " was never called", label(static_cast<int>(s.cursor)), &missing,
         nullptr, Json::array());
  }
  if (s.pending.active) unconfirmed();
  if (!thrown)
    for (size_t k = 0; k < actual.outs.size(); ++k)
      if (const Json* out = out_form_at(rec, k)) check_out(*out, k, actual.outs[k], Json(), Json::array(), base);
  if (rec.has("exception")) {
    if (!thrown) {
      Json got = Json::object();
      got.set("result", result_json(actual));
      fail("missing_exception", e.id + " returned instead of throwing", Json(), &rec["exception"], &got, Json::array());
    }
    check_exception(rec, base + ".exc", thrown, Json(), Json::array());
  } else if (e.ctor) {
    bind_object(rec["ctor"]["set"].s, obj, e.cls);
  } else if (result_call) {
    if (kImplementation) {
      bool same = s.result_value && s.result_value->equal && actual.addr && actual.vtype &&
                          *actual.vtype == *s.result_value->type
                      ? s.result_value->equal(s.result_value->data.get(), actual.addr)
                      : s.result_json == actual.value;
      if (!same) {
        Json got = Json::object();
        got.set("result", result_json(actual));
        fail("result_mismatch", rec["fn"].s + " returned " + result_json(actual).dump() + ", not what " +
                                    full_id(result_form["fn"].s) + " returned",
             Json(), &result_form, &got, Json::array());
      }
    } else {
      check_result(result_form.has("result") ? &result_form["result"] : nullptr, actual, Json(), base);
    }
  } else {
    check_result(rec.has("result") ? &result_form : nullptr, actual, Json(), base);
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
  // The record's own checks, on any bound name, now the call has returned
  // (REPLAY.md "JSONL recording format"); their values' paths are r<k>Rk<j>.
  run_checks(rec, nullptr, "", Json(), base + "R");
  ++s.verified;
  s.top = -1;
}

/** Every function a record uses in this view must be in the generated map: ERROR otherwise. */
void check_names(const Json& rec) {
  entry_for(rec["fn"].s);
  const Json& result = rec["result"];
  for (const Json& chk : result["check"].a) entry_for(chk["fn"].s);
  for (const Json& chk : rec["check"].a) entry_for(chk["fn"].s);
  if (!kImplementation) return;  // the surface view makes only the top-level calls
  for (const Json& c : rec["calls"].a) check_names(c);
  if (result.has("fn")) check_names(result);
}

}  // namespace

// ---- called by hooks and generated code ---------------------------------------------

/** A type's name as the source writes it. */
std::string type_name(const std::type_info& type) {
#if defined(__GNUC__) || defined(__clang__)
  int status = 0;
  char* d = ::abi::__cxa_demangle(type.name(), nullptr, nullptr, &status);  // cxxabi.h's, not replay::abi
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

char32_t one_character(const char* s, std::size_t n, char32_t max, const std::type_info& type) {
  const auto* u = reinterpret_cast<const unsigned char*>(s);
  std::size_t len = n == 0 ? 0 : u[0] < 0x80 ? 1 : (u[0] >> 5) == 0x6 ? 2 : (u[0] >> 4) == 0xE ? 3 : (u[0] >> 3) == 0x1E ? 4 : 0;
  std::string name = type_name(type);
  if (len == 0 || len != n)
    fail_error("invalid_recording", "a " + name + " holds one character, not \"" + std::string(s, n) + "\"");
  char32_t c = len == 1 ? u[0] : u[0] & (0x7F >> len);
  for (std::size_t k = 1; k < len; ++k) c = (c << 6) | (u[k] & 0x3F);
  if (c > max)
    fail_error("invalid_recording", "\"" + std::string(s, n) + "\" doesn't fit in a " + name +
                                        (max == 0x7F ? ", which holds an ASCII character" : ""));
  return c;
}

void bare_character(const std::string& written, const std::type_info& type) {
  std::string name = type_name(type);
  fail_error("invalid_recording", written + " where a " + name + " goes: a character is written with its type, as "
                                      "{\"type\": \"" + name + "\", \"value\": " + written + "}");
}

Json character_json(long long code, long long max, const std::type_info& type) {
  Json j = Json::object().set("type", type_name(type));
  if (code < 0 || code > max || (code >= 0xD800 && code <= 0xDFFF)) return j.set("value", Json(code));
  auto c = static_cast<unsigned long>(code);
  std::string s;
  if (c < 0x80) {
    s += static_cast<char>(c);
  } else if (c < 0x800) {
    s += static_cast<char>(0xC0 | (c >> 6));
    s += static_cast<char>(0x80 | (c & 0x3F));
  } else if (c < 0x10000) {
    s += static_cast<char>(0xE0 | (c >> 12));
    s += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
    s += static_cast<char>(0x80 | (c & 0x3F));
  } else {
    s += static_cast<char>(0xF0 | (c >> 18));
    s += static_cast<char>(0x80 | ((c >> 12) & 0x3F));
    s += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
    s += static_cast<char>(0x80 | (c & 0x3F));
  }
  return j.set("value", Json(s));
}

std::string describe(std::exception_ptr e) {
  try {
    std::rethrow_exception(e);
  } catch (const std::exception& x) {
    return type_name(typeid(x)) + ": " + x.what();
  } catch (...) {
    return "an exception of a type the recording doesn't name";
  }
}

void push_env(Env* e) {
  e->thread = std::this_thread::get_id();
  st().envs.push_back(e);
}
void pop_env() { st().envs.pop_back(); }

bool compare_failed(int index) {
  st().compare = index;
  return false;
}

const void* bound_address(const char* name, const std::type_info& type) {
  const Name& n = lookup(name);
  if (n.object) {
    if (!n.ptr) fail_error("invalid_recording", std::string(name) + " is used inside a value before its first use binds it");
    return n.ptr;  // an object: its class isn't kept, so the code's own type is trusted
  }
  if (!n.value || !n.value->data)
    fail_error("invalid_recording", std::string(name) + " is bound to a value Replay keeps no copy of, so it can't be "
                                                       "used inside a value");
  if (*n.value->type != type)
    fail_error("invalid_recording", std::string(name) + " is a " + type_name(*n.value->type) + ", not a " +
                                        type_name(type));
  return n.value->data.get();
}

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

/**
 * Whether `self` stands for `name` as the copy a top-level {"copied": name}
 * argument made, which the code under test calls in its place (REPLAY.md
 * "Names"). The copy's address isn't known before its first call, since a
 * type copied byte for byte has no constructor to hook, so the receiver of
 * the first call listed under the name is bound to it for the record.
 */
bool copy_of(const std::string& name, const void* self) {
  State& s = st();
  bool copied = false;
  for (const Json& a : s.records[static_cast<size_t>(s.top)]["pargs"].a)
    copied = copied || (a.kind == Json::Object && a.has("copied") && a["copied"].s == name);
  if (!copied) return false;
  auto it = s.copy_aliases.find(name);
  if (it != s.copy_aliases.end()) return it->second == self;
  s.copy_aliases[name] = self;
  return true;
}

[[noreturn]] void fail_error(const std::string& reason, const std::string& message) {
  Json r = Json::object();
  r.set("status", "ERROR").set("reason", reason).set("message", message);
  write(r);
  std::fflush(nullptr);
  std::_Exit(2);
}

CallState begin_call(const char* id, const void* self, const Json& args, bool ctor, const View* views) {
  State& s = st();
  if (s.depth > 0 || s.top < 0 || s.in_init) return CallState{};
  if (s.own_call && std::strcmp(id, s.own_call) == 0) {  // Replay's own top-level call
    if (!s.own_seen) {
      s.own_seen = true;
      s.own_self = self;
      return CallState{};
    }
    if (ctor && self == s.own_self) return CallState{};  // the constructor's other variant, on the same object
  }
  if (s.pending.active) unconfirmed();  // a copy or move must happen before the next call
  int index = static_cast<int>(s.cursor);
  std::string base = path_of(s.top, index);
  Json actual = Json::object();
  actual.set("fn", id).set("pargs", args);
  if (s.cursor >= s.expected.size())
    fail("unexpected_call", std::string(id) + " was called, but the recording expects no further call in this record",
         label(index), nullptr, &actual, caller_frames());
  const Json& exp = *s.expected[s.cursor];
  if (full_id(exp["fn"].s) != id)
    fail("call_mismatch", "expected " + full_id(exp["fn"].s) + ", got " + id, label(index), &exp, &actual,
         caller_frames());
  if (!ctor && !self) {  // a free function or a static member: no receiver
    if (exp.has("obj")) fail_error("invalid_recording", full_id(exp["fn"].s) + " is a free function: it takes no obj");
  } else if (!ctor) {
    if (!exp.has("obj")) fail_error("invalid_recording", full_id(exp["fn"].s) + " is a member function: it needs an obj");
    Name& want = lookup(exp["obj"]["get"].s);
    if (want.object && want.first_use) {  // returned in registers: the first call on it says where it is
      want.ptr = self;
      want.first_use = false;
    } else if ((!want.object || want.ptr != self) && !copy_of(exp["obj"]["get"].s, self)) {
      fail("receiver_mismatch", std::string(id) + " was called on another object", label(index), &exp, &actual,
           caller_frames());
    }
  }
  const Json& want_args = exp["pargs"];
  bool same = want_args.a.size() == args.a.size();
  std::string unbound;  // why an argument that is a name's first use can't say where the name is
  for (size_t k = 0; same && k < want_args.a.size(); ++k) {
    const Json& form = want_args.a[k];
    const View& view = views[k];
    if (form.has("copied") || form.has("moved")) {  // the parameter must have been copied or moved from the name
      bool move = form.has("moved");
      std::string name = form[move ? "moved" : "copied"].s;
      Name& source = lookup(name);
      auto it = view.identity ? s.constructions.find(view.identity) : s.constructions.end();
      if (source.object && source.first_use && it != s.constructions.end() && it->second.first == move) {
        // Not bound yet: returned with no pointer to it, and this copy or move
        // is its first use, so the source of the copy or move is where it is.
        source.ptr = it->second.second;
        source.first_use = false;
      }
      const void* from = source.ptr;
      if (it == s.constructions.end() || it->second.first != move || it->second.second != from) {
        std::string what = it == s.constructions.end() ? "isn't a copy or a move of anything"
                           : it->second.second != from ? "was made from another object"
                           : it->second.first          ? "was moved"
                                                       : "was copied";
        Json want = Json::object();
        want.set(move ? "moved" : "copied", name);
        fail(move ? "move_mismatch" : "copy_mismatch",
             std::string(id) + ": argument " + std::to_string(k + 1) + " " + what + ", but the recording declares a " +
                 (move ? "move" : "copy") + " of " + name,
             label(index), &want, &actual, caller_frames());
      }
      ++s.confirmed;
    } else if (form.has("get")) {
      Name& n = lookup(form["get"].s);
      if (n.object && n.first_use) {  // not bound yet: returned with no pointer to it, and this is its first use
        if (view.refers && view.identity) {  // a reference or pointer to it says where it is
          n.ptr = view.identity;
          n.first_use = false;
        } else {
          unbound = std::string(id) + ": argument " + std::to_string(k + 1) + " is the first use of " +
                    form["get"].s + ", which came back with no pointer to it, and an argument passed by value is " +
                    "a copy, so it can't say where " + form["get"].s + " is";
        }
      }
      same = n.object ? view.identity == n.ptr : bound_equals(n, view.addr, view.type, args.a[k]);
    } else if (form.has("set")) {  // out or in/out: only what goes in is checked here
      if (form.has("value")) same = value_equals(at(base, ".a", k), view.addr);
    } else if (value_form(form)) {
      same = value_equals(at(base, ".a", k), view.addr);
    }
  }
  if (!same) {
    Json want = Json::object();
    want.set("fn", full_id(exp["fn"].s)).set("pargs", want_args);
    fail("argument_mismatch",
         unbound.empty() ? std::string(id) + " expected " + want_args.dump() + ", got " + args.dump() : unbound,
         label(index), &want, &actual, caller_frames());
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
  std::string base = path_of(s.top, call.index);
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
    if (form && (form->has("copied") || form->has("moved"))) {
      transfer(call, *form, result.object, result.reference, result.trivial, true);
    } else if (form && form->has("set") && !set_with_value(*form) && result.object && !result.reference) {
      // By value: the name is the caller's object; checks run on the hook's copy of the result, its equal.
      bind_returned((*form)["set"].s, result.slot);
      run_checks(*form, result.object, (*form)["set"].s, label(call.index), base);
    } else {
      check_result(form, result, label(call.index), base);
    }
  }
  if (call.index == s.result_call) {
    s.result_value = result.copy && result.addr ? result.copy(result.addr) : nullptr;
    s.result_json = result.value;
  }
  ++s.verified;
}

void end_real_exception(const CallState& call, const char* id, std::exception_ptr e) {
  State& s = st();
  const Json& exp = *s.expected[static_cast<size_t>(call.index)];
  if (!exp.has("exception")) unexpected_exception(call, id, e);
  --s.depth;
  check_exception(exp, path_of(s.top, call.index) + ".exc", e, label(call.index), caller_frames());
  ++s.real_calls;
  ++s.verified;
}

[[noreturn]] void unexpected_exception(const CallState& call, const char* id, std::exception_ptr e) {
  State& s = st();
  const Json& exp = *s.expected[static_cast<size_t>(call.index)];
  Json a = Json::object();
  a.set("fn", id).set("exception", describe(e));
  fail("unexpected_exception", std::string(id) + " threw: " + describe(e), label(call.index), &exp, &a,
       caller_frames());
}

const Json& end_played_back(const CallState& call) {
  State& s = st();
  --s.depth;
  ++s.played_back;
  ++s.verified;
  const Json& exp = *s.expected[static_cast<size_t>(call.index)];
  if (exp.has("exception")) {
    // REPLAY.md "Played-back exceptions": built by the generated code, as the
    // recording writes it; thrown from the hook to the code under test.
    const ExceptionEntry& x = exception_at(path_of(s.top, call.index) + ".exc");
    if (!x.raise) fail_error("invalid_recording", x.path + ": the generated map can't throw " + x.name);
    {
      Internal internal;
      x.raise();
    }
  }
  static const Json none;
  return exp.has("result") ? exp["result"] : none;
}

const ValueEntry* played_value(const CallState& call) {
  State& s = st();
  const Json& exp = *s.expected[static_cast<size_t>(call.index)];
  const Json& form = exp["result"];
  if (!(value_form(form) || set_with_value(form))) return nullptr;
  const ValueEntry* e = value_at(path_of(s.top, call.index) + ".res");
  self_check(*e);
  return e;
}

bool played_binds(const CallState& call) {
  State& s = st();
  const Json& exp = *s.expected[static_cast<size_t>(call.index)];
  return exp["result"].has("set") || call.index == s.result_call;
}

void played_bind(const CallState& call, const void* value, Copier copy) {
  State& s = st();
  const Json& exp = *s.expected[static_cast<size_t>(call.index)];
  std::shared_ptr<const TypedValue> typed = recorded_value(path_of(s.top, call.index) + ".res");
  if (!typed) typed = copy(value);
  if (exp["result"].has("set")) bind_value(exp["result"]["set"].s, typed);
  if (call.index == s.result_call) {
    s.result_value = typed;
    s.result_json = typed->json;
  }
}

/** A played-back object's entry: its `type`, `pargs`, `value` or `from`, as replay_gen.py writes it; else none. */
const ValueEntry* object_entry(const CallState& call) {
  State& s = st();
  const Json& exp = *s.expected[static_cast<size_t>(call.index)];
  const Json& form = exp["result"];
  if (!form.has("pargs") && !form.has("value") && !form.has("type") && !form.has("from")) return nullptr;
  return value_at(path_of(s.top, call.index) + ".val");
}

void played_object(const CallState& call, const Json& form, const void* object, bool reference, bool trivial,
                   const void* slot) {
  if (form.has("copied") || form.has("moved")) {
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

void out_real(const CallState& call, std::size_t index, const View& actual) {
  check_out(*out_form(call, index), index, actual, label(call.index), caller_frames(),
            path_of(st().top, call.index));
}

const ValueEntry* out_played(const CallState& call, std::size_t index) {
  const Json& form = *out_form(call, index);
  if (!form.has("expected")) return nullptr;
  const ValueEntry* e = value_at(at(path_of(st().top, call.index), ".o", index));
  self_check(*e);
  return e;
}

void out_bind(const CallState& call, std::size_t index, const void* value, Copier copy) {
  std::shared_ptr<const TypedValue> recorded = recorded_value(at(path_of(st().top, call.index), ".o", index));
  bind_value((*out_form(call, index))["set"].s, recorded ? recorded : copy(value));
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
    want.set(p.move ? "moved" : "copied", p.name);
    Json actual = Json::object();
    actual.set("assignment", move ? "move" : "copy").set("from_returned_object", Json::boolean(!other_source));
    fail(p.move ? "move_mismatch" : "copy_mismatch",
         p.name + " was " + (move ? "moved" : "copied") + " into" + (other_source ? " from another object" : "") +
             ", but the recording declares a " + (p.move ? "move" : "copy") + " of what the call returned",
         label(p.call), &want, &actual, caller_frames());
  }
  ++s.confirmed;
  if (p.real) run_checks(*p.form, target, p.name, label(p.call), p.path);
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
      strip_notes(rec);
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
    if (!e.new_array_id.empty()) s.entries[e.new_array_id] = &e;
    if (e.target && !e.ctor) name_function(e.target, e.id);
  }
  for (const ValueEntry& v : map.values) s.values[v.path] = &v;
  for (const ExceptionEntry& x : map.exceptions) s.exceptions[x.path] = &x;
  for (const Json& rec : s.records) check_names(rec);
  replay_handler = on_signal;
  for (const Entry& e : map.entries)
    if (e.hooked && !e.unsettled.empty())
      fail_error("platform_check_failed",
                 e.id + " takes " + e.unsettled + " by value, and calibration didn't settle how this toolchain passes " +
                     "a class of its kind and size, so it can't be hooked: " +
                     Json::parse(REPLAY_CALIBRATION_SUMMARY)["toolchain"].s);
  std::string failures = install_hooks(map);
  if (!failures.empty()) fail_error("hook_install_failed", failures);

  s.in_init = true;
  // Calibration's facts, on the recording's own types (replay_detail.hpp,
  // FactCheck): each checked once, before setup, so that no record runs on
  // a fact that doesn't hold for a type it uses.
  std::set<std::string> checked;
  for (const Entry& e : map.entries)
    for (const FactCheck& c : e.fact_checks)
      if (checked.insert(c.key).second) {
        std::string why = c.run();
        if (!why.empty())
          fail_error("platform_check_failed",
                     why + ": " + Json::parse(REPLAY_CALIBRATION_SUMMARY)["toolchain"].s);
      }
  try {
    setup();
  } catch (...) {
    fail_error("setup_failed", describe(std::current_exception()));
  }
  s.in_init = false;
  s.teardown = std::move(teardown);
  for (size_t k = 0; k < s.records.size(); ++k) run_record(static_cast<int>(k));
  std::string teardown_error = run_teardown();
  if (!teardown_error.empty()) fail_error("teardown_failed", teardown_error);
  write(counts("PASS"));
  status_ = 0;
}
