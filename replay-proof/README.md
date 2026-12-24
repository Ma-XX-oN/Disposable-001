# Replay proof: the current design, stage 1

A throwaway experiment for RepoWorkflow's
[REPLAY.md](https://github.com/Ma-XX-oN/RepoWorkflow/blob/fix-csv-ticket-state/REPLAY.md):
does the current design work end to end, in Python and C++, on Linux, Windows
and macOS?

Stage 1 covers a Stack on an Array, REPLAY.md's own example:

- the surface and implementation views of one contract;
- the call-and-play-back rule: Replay calls the real function, and plays the
  call back when it raises the not-implemented signal (in C++, a call that
  `longjmp`s back to the hook);
- `set`/`get` names and a dotted member name, a result written as a call,
  the end check, `init`, and `symbol-table` (C++);
- a C++ header generated from the recording (`cpp/replay/replay_gen.py`);
- the controller protocol (`controller.py`) and failure reports.

Each case lays one code state (`<lang>/stages/<state>/`) over the code under
test (`<lang>/src/`) in a fresh working copy and runs one recording in one
view:

| # | State | Recording | View | Expected |
| --- | --- | --- | --- | --- |
| 1 | written | stack | surface | PASS |
| 2 | written | stack | implementation | PASS, Array calls run for real |
| 3 | array-skeleton | stack | implementation | PASS, Array calls played back |
| 4 | array-skeleton | stack | surface | FAIL `not_implemented`, `actual.fn` an Array function |
| 5 | pop-skeleton | stack | surface | FAIL `not_implemented`, `actual.fn` Stack's pop |
| 6 | array-wrong | stack | implementation | FAIL `result_mismatch`, `call: "result"` |
| 7 | written | stack-wrong-arg | implementation | FAIL `argument_mismatch`, interaction 2, call 1, frame in Stack's push |
| 8 | written | stack-missing | implementation | FAIL `missing_call` |
| 9 | stack-buffered | stack | surface / implementation | PASS / FAIL |
| 10 | written | stack-bad-name | implementation | ERROR |
| 11 | array-skeleton / written | array | surface | FAIL `not_implemented` / PASS |
| 12 | broken | stack | both | INCOMPLETE |
| 13 | cases 1 to 5 | | | `init`'s setup and teardown ran, teardown also after a FAIL |
| 14 | written | | production | Python: Replay neither importable nor loaded. C++: no Replay or frida-gum code in the binary |
| 15 | written | stack-extra-call | implementation | FAIL `unexpected_call`, interaction 2, call 1 |
| 16 | written | stack-wrong-function | implementation | FAIL `call_mismatch`, interaction 2, call 1 |
| 17 | written | stack-wrong-receiver | implementation | FAIL `receiver_mismatch`, interaction 3, call 1 |
| 18 | stack-scratch | stack-scratch | implementation | FAIL `member_mismatch`, interaction 1 |
| 19 | array-throws | stack | surface / implementation | FAIL `unexpected_exception`, interaction 4 / and `call: "result"` |
| 20 | written | stack-bad-setup | surface | ERROR `setup_failed` |
| 21 | written | stack-bad-teardown | surface | ERROR `teardown_failed` |
| 22 | written | stack-malformed | surface | ERROR `invalid_recording` |
| 23 | init-broken | stack | surface | INCOMPLETE, reason `init_parse_failed` (Python) or `init_build_failed` (C++) |

Run one language: `python run_cases.py <python|cpp>`.
