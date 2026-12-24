// The fixed C++ runner (REPLAY.md "Build and run protocol"): the build names
// the surface's header in API_FILE (API_FILE1 to API_FILE9 for headers it
// doesn't include) and the header generated from the recording in
// REPLAY_GENERATED, which holds the map of names to functions and members,
// the include of init.file, SETUP_CALL and TEARDOWN_CALL.

#include API_FILE
#ifdef API_FILE1
#include API_FILE1
#endif
#ifdef API_FILE2
#include API_FILE2
#endif
#ifdef API_FILE3
#include API_FILE3
#endif
#ifdef API_FILE4
#include API_FILE4
#endif
#ifdef API_FILE5
#include API_FILE5
#endif
#ifdef API_FILE6
#include API_FILE6
#endif
#ifdef API_FILE7
#include API_FILE7
#endif
#ifdef API_FILE8
#include API_FILE8
#endif
#ifdef API_FILE9
#include API_FILE9
#endif
#include <Replay.hpp>
#include REPLAY_GENERATED

int main() {
  Replay replay([] { SETUP_CALL; }, [] { TEARDOWN_CALL; }, symbol_map);
  return replay.result();
}
