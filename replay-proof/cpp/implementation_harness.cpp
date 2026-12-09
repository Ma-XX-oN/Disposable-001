// Implementation side: drives the recording straight into the real FixedArray.
// C++ has no reflection, so this harness maps the recorded function names to
// FixedArray's calls itself.

#include <exception>
#include <map>
#include <memory>
#include <string>

#include "fixedarray.h"
#include "replay_engine.h"

int main() {
  try {
    replay::Engine eng;
    std::map<std::string, std::unique_ptr<FixedArray>> objects;
    for (const Json& exp : eng.interactions()) {
      const std::string fid = "FixedArray." + exp["fn"].s;
      if (!eng.claimed(fid)) eng.fail("unclaimed_function", fid + " is not claimed", &exp);
      const Json& args = exp["pargs"];
      Json result;
      if (exp["fn"].s == "__init__") {
        objects[exp["ctor"]["var"].s] = std::make_unique<FixedArray>(static_cast<int>(args.a[0].i));
      } else {
        FixedArray& a = *objects.at(exp["obj"]["var"].s);
        if (exp["fn"].s == "set") {
          a.set(static_cast<int>(args.a[0].i), static_cast<int>(args.a[1].i));
        } else if (exp["fn"].s == "get") {
          result = Json(a.get(static_cast<int>(args.a[0].i)));
        } else {
          eng.fail("call_mismatch", "unknown FixedArray function " + exp["fn"].s, &exp);
        }
        eng.check_result(result);
      }
      eng.advance(true);
    }
    Json result = eng.finish();
    replay::Engine::write_result(result);
    return result["status"].s == "PASS" ? 0 : 1;
  } catch (const std::exception& e) {
    Json r = Json::object();
    r.set("status", "ERROR").set("reason", "harness_error").set("message", e.what());
    replay::Engine::write_result(r);
    return 2;
  }
}
