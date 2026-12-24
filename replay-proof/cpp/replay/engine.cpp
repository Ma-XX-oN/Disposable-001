// Replay's C++ engine for the proof (REPLAY.md): reads the recording, makes the
// top-level calls, matches intercepted calls (implementation view, built with
// REPLAY_INTERCEPT), plays back calls whose function raises the
// not-implemented signal, and writes the result.  The first failure writes the
// result and ends the process.

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <stdexcept>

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
  Json value;                 // a value
  std::string cls;            // the object's class, for its dotted names
};

struct State {
  Json config;
  std::vector<Json> records;
  std::map<std::string, std::string> table;  // symbol-table name -> full identifier
  std::map<std::string, const Entry*> entries;
  const SymbolMap* map = nullptr;
  std::map<std::string, Name> names;
  std::vector<std::unique_ptr<SlotBase>> kept;
  std::vector<Env*> envs;
  int depth = 0;  // > 0 while an intercepted function's own code runs
  int top = -1;   // the running top-level record
  std::vector<const Json*> expected;
  size_t cursor = 0;
  int result_call = -1;
  Json result_value;
  std::vector<std::string> members;  // dotted names a constructor bound in this record
  long long verified = 0, played_back = 0, real_calls = 0;
  void* signal_where = nullptr;
  std::function<void()> teardown;
  bool in_init = false;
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
      .set("real_calls", s.real_calls);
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

const Name& lookup(const std::string& name) {
  auto it = st().names.find(name);
  if (it == st().names.end()) fail_error("invalid_recording", name + " is used before it is bound");
  return it->second;
}

/** A recorded in-argument as the value it stands for. */
Json argument(const Json& form) {
  if (form.has("get")) {
    const Name& n = lookup(form["get"].s);
    if (n.object) fail_error("invalid_recording", form["get"].s + " is an object; stage 1 passes values only");
    return n.value;
  }
  return form;
}

Json arguments(const Json& forms) {
  Json out = Json::array();
  for (const Json& f : forms.a) out.push(argument(f));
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

/** Check a returned value against a result form; null form means unchecked. */
void check_result(const Json* form, const Json& actual, const Json& call) {
  if (!form || form->kind == Json::Null) return;
  Json got = Json::object();
  got.set("result", actual);
  if (form->has("get")) {
    const Name& n = lookup((*form)["get"].s);
    if (n.object || n.value != actual)
      fail("result_mismatch", "expected the value bound to " + (*form)["get"].s + ", got " + actual.dump(), call,
           form, &got, Json::array());
    return;
  }
  if (form->has("set")) {
    if (form->has("expected") && (*form)["expected"] != actual)
      fail("result_mismatch", "expected " + (*form)["expected"].dump() + ", got " + actual.dump(), call, form, &got,
           Json::array());
    bind_value((*form)["set"].s, actual);
    return;
  }
  if (*form != actual)
    fail("result_mismatch", "expected " + form->dump() + ", got " + actual.dump(), call, form, &got, Json::array());
}

/** What a played-back call answers with. */
Json played_back_value(const Json* form) {
  if (!form || form->kind == Json::Null) return Json();
  if (form->has("get")) return lookup((*form)["get"].s).value;
  if (form->has("set")) {
    Json v = (*form)["expected"];
    bind_value((*form)["set"].s, v);
    return v;
  }
  return *form;
}

const Entry& entry_for(const std::string& fn) {
  auto it = st().entries.find(full_id(fn));
  if (it == st().entries.end())
    fail_error("unknown_name", fn + " (" + full_id(fn) + ") isn't in the generated map; rebuild after changing the recording");
  return *it->second;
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
  Json args = arguments(rec["pargs"]);
  Json actual;
  void* obj = nullptr;
  std::string err;
  Env env;
  save_gum(&env);
  push_env(&env);
  if (setjmp(env.buf) == 0) {
    std::string thrown;
    try {
      if (e.ctor) {
        obj = e.construct(args.a, err);
      } else {
        const Name& target = lookup(rec["obj"]["get"].s);
        if (!target.object) fail_error("invalid_recording", rec["obj"]["get"].s + " isn't an object");
        actual = e.call(const_cast<void*>(target.ptr), args.a, err);
      }
    } catch (const std::exception& ex) {
      thrown = ex.what();
    } catch (...) {
      thrown = "an exception that isn't a std::exception";
    }
    pop_env();
    if (!thrown.empty()) {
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
  if (e.ctor) bind_object(rec["ctor"]["set"].s, obj, e.cls);
  if (result_call) {
    if (kImplementation) {
      if (s.result_value != actual) {
        Json got = Json::object();
        got.set("result", actual);
        fail("result_mismatch", rec["fn"].s + " returned " + actual.dump() + ", not what " +
                                    full_id(result_form["fn"].s) + " returned",
             Json(), &result_form, &got, Json::array());
      }
    } else {
      check_result(&result_form["result"], actual, Json());
    }
  } else {
    check_result(&result_form, actual, Json());
  }
  for (const std::string& name : s.members) {
    size_t dot = name.find('.');
    std::string owner_name = name.substr(0, dot);
    const Name& owner = lookup(owner_name);
    std::string member = name.substr(dot + 1);
    const MemberEntry* m = nullptr;
    for (const MemberEntry& me : s.map->members)
      if (me.cls == owner.cls && me.member == member) m = &me;
    if (!m) fail_error("unknown_name", name + ": " + owner.cls + " has no member " + member + " in the generated map");
    if (m->address(owner.ptr) != lookup(name).ptr) {
      Json want = Json::object();
      want.set("member", name);
      fail("member_mismatch", name + " is not the object its constructor built", Json(), &want, nullptr, Json::array());
    }
  }
  ++s.verified;
  s.top = -1;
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

void keep(std::unique_ptr<SlotBase> slot) { st().kept.push_back(std::move(slot)); }

[[noreturn]] void fail_error(const std::string& reason, const std::string& message) {
  Json r = Json::object();
  r.set("status", "ERROR").set("reason", reason).set("message", message);
  write(r);
  std::fflush(nullptr);
  std::_Exit(2);
}

CallState begin_call(const char* id, const void* self, const Json& args, bool ctor) {
  State& s = st();
  if (s.depth > 0 || s.top < 0 || s.in_init) return CallState{};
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
    const Name& want = lookup(exp["obj"]["get"].s);
    if (!want.object || want.ptr != self)
      fail("receiver_mismatch", std::string(id) + " was called on another object", label(index), &exp, &actual,
           caller_frames());
  }
  Json want_args = arguments(exp.has("pargs") ? exp["pargs"] : Json::array());
  if (want_args != args) {
    Json want = Json::object();
    want.set("fn", full_id(exp["fn"].s)).set("pargs", want_args);
    fail("argument_mismatch", std::string(id) + " expected " + want_args.dump() + ", got " + args.dump(), label(index),
         &want, &actual, caller_frames());
  }
  ++s.cursor;
  ++s.depth;
  return CallState{false, index};
}

void end_real(const CallState& call, const Json& result, const void* self) {
  State& s = st();
  --s.depth;
  ++s.real_calls;
  const Json& exp = *s.expected[static_cast<size_t>(call.index)];
  if (exp.has("ctor")) {
    std::string name = exp["ctor"]["set"].s;
    bind_object(name, self, entry_for(exp["fn"].s).cls);
    if (name.find('.') != std::string::npos) s.members.push_back(name);
  } else {
    check_result(exp.has("result") ? &exp["result"] : nullptr, result, label(call.index));
  }
  if (call.index == s.result_call) s.result_value = result;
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
  static Json value;
  value = played_back_value(exp.has("result") ? &exp["result"] : nullptr);
  if (call.index == s.result_call) s.result_value = value;
  return value;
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
  for (const Entry& e : map.entries) s.entries[e.id] = &e;
  for (const Json& rec : s.records) {
    entry_for(rec["fn"].s);
    if (kImplementation)
      for (const Json& c : rec["calls"].a) entry_for(c["fn"].s);
  }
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
