// Replay's test-only engine for the proof (never shipped): recording, claims,
// playback/verification bookkeeping, the end check and the result file.
// Interception itself lives in the usage driver (frida-gum).

#pragma once

#include <functional>
#include <map>
#include <string>
#include <vector>

#include "json.h"

namespace replay {

/** Playback and verification state for one recording. */
class Engine {
public:
  /** Load REPLAY_RECORDING and the claims in REPLAY_CLAIMS. */
  Engine();

  /** What begin() decided for the current interaction. */
  struct Plan {
    bool claimed;          ///< run the real function and verify it
    const Json* expected;  ///< the interaction record
  };

  /**
   * Check a surface call against the next interaction (receiver, function,
   * arguments).  Fails the run on a mismatch.
   */
  Plan begin(const std::string& cls, const std::string& fn, const void* self, const Json& args);

  /** Claimed calls: compare the real result with the recording. */
  void check_result(const Json& actual);

  /** Constructor calls: bind the new instance to the recorded variable. */
  void bind(const void* self);

  /** Finish the current interaction. */
  void advance(bool claimed);

  /** End check; returns the result object. */
  Json finish();

  /** Write the result, then exit with 1 (FAIL). */
  [[noreturn]] void fail(const std::string& reason, const std::string& message,
                         const Json* expected = nullptr, const Json* actual = nullptr);

  /** Interactions in the recording. */
  const std::vector<Json>& interactions() const { return interactions_; }

  /** Whether "Class.fn" is claimed. */
  bool claimed(const std::string& fid) const { return claims_.count(fid) != 0; }

  /** Result object for the current state. */
  Json result() const;

  /** Write a result object to REPLAY_RESULT. */
  static void write_result(const Json& result);

  int depth = 0;           ///< > 0 while a claimed function's real body runs
  int real_calls = 0;      ///< claimed calls that ran real code
  int played_back = 0;     ///< unclaimed calls answered from the recording
  size_t cursor = 0;       ///< index of the next interaction

  /** Supplies stack frames (file, line, function) for a FAIL; may be empty. */
  std::function<Json()> frames;

private:
  std::vector<Json> interactions_;
  std::map<std::string, std::string> claims_;
  std::map<std::string, const void*> vars_;
};

}  // namespace replay
