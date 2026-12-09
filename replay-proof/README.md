# Replay proof: Stack on FixedArray

A throwaway experiment for RepoWorkflow's [REPLAY.md](https://github.com/Ma-XX-oN/RepoWorkflow/blob/fix-csv-ticket-state/REPLAY.md):
can a consumer (`Stack`) be tested against a recorded provider (`FixedArray`)
in Python, JavaScript and C++, on Linux, Windows and macOS, without any Replay
code in the production build?

Each language has the same `Stack` built on a `FixedArray`, a recording of the
`FixedArray` calls the `Stack` makes (`array.jsonl`), a deliberately wrong copy
(`array-wrong.jsonl`), and two claims directories: `claims-none` (FixedArray not
implemented yet) and `claims-array` (FixedArray claimed).

| Case | Checks |
| --- | --- |
| A | Usage side, FixedArray unclaimed: all six calls are played back. |
| B | Usage side, FixedArray claimed: the real FixedArray runs, and each call is still verified. |
| C | Implementation side: the recording drives the real FixedArray directly. |
| D | Implementation side with nothing claimed: FAIL, `unclaimed_function`. |
| E | Wrong recording: FAIL, `argument_mismatch` at interaction 2, located at Stack's `set` call. |
| F | Production build: correct output, and no Replay or frida-gum code. |

Interception per language:

- **Python:** `@replay` (`replay_hook.py`) returns the function unchanged unless
  a harness installed an engine before import.
- **JavaScript:** `replayClass()` (`replay_hook.mjs`) returns the class unchanged
  unless a harness installed an engine before import.
- **C++:** no Replay code in `Stack` or `FixedArray`.  The usage build replaces
  `FixedArray`'s constructor, `set()` and `get()` with frida-gum trampolines,
  with inlining turned off (`-fno-inline` / `/Ob0`) so the header-defined
  functions keep one shared, hookable copy.

Run one language: `python run_cases.py <python|js|cpp>`.
