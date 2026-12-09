// Replay's test-only engine for the proof; see replay_engine.h.

#include "replay_engine.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace fs = std::filesystem;

namespace replay {

namespace {

std::string env(const char* name) {
  const char* v = std::getenv(name);
  if (!v) throw std::runtime_error(std::string(name) + " is not set");
  return v;
}

std::string describe(const Json& rec) {
  std::string out = rec["fn"].s + "(";
  const Json& args = rec["pargs"];
  for (size_t k = 0; k < args.a.size(); ++k) out += (k ? ", " : "") + args.a[k].dump();
  return out + ")";
}

}  // namespace

Engine::Engine() {
  std::ifstream in(env("REPLAY_RECORDING"));
  if (!in) throw std::runtime_error("cannot open REPLAY_RECORDING");
  std::string line;
  bool first = true;
  while (std::getline(in, line)) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (line.find_first_not_of(" \t") == std::string::npos) continue;
    Json rec = Json::parse(line);
    if (first) { first = false; continue; }  // configuration record
    interactions_.push_back(rec);
  }
  std::vector<fs::path> files;
  for (const auto& entry : fs::directory_iterator(env("REPLAY_CLAIMS")))
    if (entry.path().extension() == ".txt") files.push_back(entry.path());
  std::sort(files.begin(), files.end());
  for (const auto& file : files) {
    std::ifstream cf(file);
    while (std::getline(cf, line)) {
      line.erase(line.find_last_not_of(" \t\r") + 1);
      line.erase(0, line.find_first_not_of(" \t"));
      if (line.empty()) continue;
      if (claims_.count(line))
        throw std::runtime_error(line + " is claimed in two files");
      claims_[line] = file.filename().string();
    }
  }
}

Engine::Plan Engine::begin(const std::string& cls, const std::string& fn, const void* self,
                           const Json& args) {
  Json actual = Json::object();
  actual.set("fn", fn).set("pargs", args);
  if (cursor >= interactions_.size())
    fail("extra_interaction", cls + "." + describe(actual) + " called after the recording ended",
         nullptr, &actual);
  const Json& exp = interactions_[cursor];
  bool ok;
  if (fn == "__init__") {
    ok = exp["obj"].kind == Json::String && exp["obj"].s == cls && exp["fn"].s == "__init__";
  } else {
    const Json& var = exp["obj"]["var"];
    auto it = vars_.find(var.s);
    ok = exp["fn"].s == fn && var.kind == Json::String && it != vars_.end() && it->second == self;
  }
  if (!ok)
    fail("call_mismatch", "expected " + describe(exp) + ", got " + cls + "." + describe(actual),
         &exp, &actual);
  Json want_args = exp.has("pargs") ? exp["pargs"] : Json::array();
  if (want_args != args) {
    Json want = Json::object();
    want.set("fn", exp["fn"]).set("pargs", want_args);
    fail("argument_mismatch",
         cls + "." + exp["fn"].s + " expected " + describe(exp) + ", got " + describe(actual),
         &want, &actual);
  }
  return Plan{claimed(cls + "." + fn), &exp};
}

void Engine::check_result(const Json& actual) {
  const Json& exp = interactions_[cursor];
  if (exp["result"] != actual) {
    Json got = Json::object();
    got.set("fn", exp["fn"]).set("result", actual);
    fail("result_mismatch",
         exp["fn"].s + " expected " + exp["result"].dump() + ", got " + actual.dump(), &exp, &got);
  }
}

void Engine::bind(const void* self) { vars_[interactions_[cursor]["ctor"]["var"].s] = self; }

void Engine::advance(bool was_claimed) {
  (was_claimed ? real_calls : played_back) += 1;
  ++cursor;
}

Json Engine::result() const {
  Json r = Json::object();
  r.set("status", "PASS")
      .set("verified", static_cast<long long>(cursor))
      .set("expected_interactions", static_cast<long long>(interactions_.size()))
      .set("real_calls", real_calls)
      .set("played_back", played_back);
  return r;
}

Json Engine::finish() {
  if (cursor < interactions_.size()) {
    const Json& exp = interactions_[cursor];
    Json r = result();
    r.set("status", "FAIL")
        .set("reason", "missing_interaction")
        .set("message", describe(exp) + " was never called")
        .set("interaction", static_cast<long long>(cursor + 1))
        .set("expected", exp)
        .set("stack", Json::array());
    return r;
  }
  return result();
}

void Engine::fail(const std::string& reason, const std::string& message, const Json* expected,
                  const Json* actual) {
  Json r = result();
  r.set("status", "FAIL")
      .set("reason", reason)
      .set("message", message)
      .set("interaction", static_cast<long long>(cursor + 1));
  if (expected) r.set("expected", *expected);
  if (actual) r.set("actual", *actual);
  r.set("stack", frames ? frames() : Json::array());
  write_result(r);
  std::fflush(nullptr);
  std::_Exit(1);
}

void Engine::write_result(const Json& result) {
  std::ofstream out(env("REPLAY_RESULT"));
  out << result.dump() << "\n";
}

}  // namespace replay
