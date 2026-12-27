// The fixed C++ runner (REPLAY.md "Build and run protocol"): the header
// generated from the recording, named by REPLAY_GENERATED, holds the
// recording's imports, the map of names to functions, members, values and
// exceptions, SETUP_CALL and TEARDOWN_CALL.

#include <Replay.hpp>
#include REPLAY_GENERATED

int main() {
  Replay replay([] { SETUP_CALL; }, [] { TEARDOWN_CALL; }, symbol_map);
  return replay.result();
}
