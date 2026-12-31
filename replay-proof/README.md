# Replay proof: the current design, stages 1, 2, 3a, 3b, 3c, 3d, 3e, 3f and 3g

A throwaway experiment for RepoWorkflow's
[REPLAY.md](https://github.com/Ma-XX-oN/RepoWorkflow/blob/fix-csv-ticket-state/REPLAY.md):
does the current design work end to end, in Python and C++, on Linux, Windows
and macOS?

Stage 1 covers a Stack on an Array, REPLAY.md's own example:

- the surface and implementation views of one contract;
- the call-and-play-back rule: Replay calls the real function, and plays the
  call back when it raises the not-implemented signal (in C++, a call that
  jumps back to the hook's `setjmp`: with `longjmp`, or on Windows with
  `RtlRestoreContext`, since stage 3e);
- `set`/`get` names and a dotted member name, a result written as a call,
  the end check, `init`, and `symbol-table` (C++);
- a C++ header generated from the recording (`cpp/replay/replay_gen.py`);
- the controller protocol (`controller.py`, `harness/controller.cmake` since
  2026-12-30) and failure reports.

Stage 2 covers a Client on a Pool of Connections, from REPLAY.md's examples:

- returned objects: bound with `set`, or copied or moved into a name, which
  C++ confirms through the copy and move assignment operators it hooks, and
  Python by the copy not being the returned object;
- `check` calls and when they run, and a failing check's index;
- played-back objects: `object.__new__` in Python; in C++ a real
  constructor, the default one or the one `pargs` chooses, returned by value
  or by reference;
- expected exceptions, real and played back, and a trivially copyable type
  (C++'s Ticket), which is moved with no call to hook.

Stage 3a covers a Keeper, a Meter and a Gauge:

- `set` on an object a hooked call returns by value: in C++ the caller's
  object, from the hidden pointer the call arrived with, or, for a type
  returned in registers, the receiver of the first call on it;
- out and in/out parameters, at the top level and in `calls`, checked after a
  real call and written into when played back;
- the Values forms: Python's tuple, set, bytes, a dict with integer keys,
  NaN, infinity and `epsilon`; C++'s `double` and `std::vector`;
- a C++ exception played back by its type alone, and Python's `type` checked
  on a real result.

Stage 3b covers a Borrower on a Depot:

- arguments copied or moved into a by-value parameter, at the top level and
  in `calls`: C++ confirms them by hooking the copy and move constructors,
  and its hooks pass a by-value argument through by address; Python checks a
  copy isn't the named object;
- results by `std::unique_ptr`, `std::shared_ptr` and raw pointer, played
  back as REPLAY.md's ownership table says, and `null` for a null pointer;
- a `noexcept` function not written yet, and a signal crossing a hook: a
  written function whose callee isn't written is played back itself;
- `new T(...)` told from a plain construction in `calls` (C++).

Stage 3c covers a Recorder on Kinds, and changes how every recording works:

- `imports`: each recording names the files it brings in, as include or
  import statements, and its names resolve as code written after them would
  see them; no command names a source file;
- C++ values made as the program would make them: the generated header holds,
  for each value the recording writes, the code that makes it (a literal, a
  braced list, `T{...}` or `T(...)`) and compares it with `operator==`; every
  integer and floating-point type, characters (written as a string or a
  number until stage 3e, and since then only with their type), string views,
  a string view of a library's own, standard containers, braces versus
  parentheses, and an explicit constructor;
- `compare`: a call whose result is checked in place of `==`, with the
  placeholders `{"use": "actual"}`, `{"use": "expected"}` and `{"use": "value"}`:
  C strings by `std::strcmp` and characters with no NUL after them by
  `std::memcmp` (C++), numbers by `math.isclose` (Python); a bound with an
  operator, a range as a list of calls, an in/out parameter's value coming
  out against its value going in, and a comparator of the code's own; a
  played-back value checked against its own `compare` before the code under
  test gets it (since stage 3d, part 4);
- `symbol`: a constant named as the code names it, an enumerator in both
  languages and `std::nullopt` in C++; `null` is only ever a null pointer;
- Python's `{"type": T, "value": v}` as `T(v)` and `{"type": T, "pargs":
  [...]}` as `T(*pargs)`, for any type the imports make visible;
- an exception of any type, including a C++ one that isn't a
  `std::exception`;
- `note` (called `description` until stage 3e), which Replay ignores.

Stage 3d, part 1a, covers a Plan on a Geo:

- C++: a `Vec3` (three doubles), which arm64 returns in registers, bound at
  its first use, and a `Triple` (three long longs), returned through memory;
- C++: by-value arguments passed on as they came, checked by counting their
  copies and destructions against the same call to an unhooked twin: with
  MSVC a `Token`, whose only non-trivial member is its destructor, comes in
  a register and is passed on as its bytes; a `Lease`, with its own copy
  constructor, comes by address;
- C++: the not-implemented signal's jump never runs destructors, since with
  MSVC the jump buffer's `Frame` is zeroed, without which MSVC's `longjmp`
  unwinds (since stage 3e, Windows restores a captured context instead);
- both: a played-back result of an abstract type, built as the class `type`
  names, and an ERROR without `type`.

Stage 3d, part 1b, covers a Chooser that calls back what it's given:

- free functions, at the top level and in `calls`, with no `obj`;
- a function passed as a value (C++ `{"type": "bool(int, int)", "value":
  "less(int, int)"}`, Python `{"type": "function", "value": "less"}`), and
  an object with a call operator, constructed by a record and passed by
  name; the calls the API under test makes to them are checked, and played
  back from the recording while they're skeletons;
- a callable built by Replay from its type alone (`{"type": "Less"}`), whose
  copy has no name, so its calls aren't listed.

Stage 3d, part 2, covers a Shop (C++):

- every kind of `new` told from a plain construction: `new`, `new
  (std::nothrow)`, a class's own `operator new` and an aligned one, named
  `new T::T(...)`, and `new T[2]{...}`, named `new[] T::T(...)`, one record
  per element; each allocation's kind comes from the call instruction that
  made it, and a `new[]`'s element is matched by its address in it;
- a `std::unique_ptr` with a deleter of its own, played back from the
  function its `from` names, which Replay calls for real, so the deleter
  frees what it expects; without `from`, an ERROR.

Stage 3d, part 3, adds to the Kinds contract (case 61):

- a name bound during the run, inside a value: `[{"get": "five"}, 1, 2]`
  passed as an argument, `[{"get": "five"}, 5, 5]` checked as a result, and
  an object's name in an array argument; in C++ the generated code calls
  `replay::bound<T>("five")` when it makes the value, which copies what the
  name is bound to at that point of the run, as the program would copy it
  into a braced list;
- C++: a number with a fraction where a `long double` goes, written as both
  a `double` and a `long double` literal so it keeps the digits a `double`
  can't hold.

Stage 3d, part 4, follows three decisions of 2026-12-28:

- the self-check at playback: a played-back value, a result or an out
  parameter's `expected`, must pass its own `compare` before the code under
  test gets it, or the recording is an ERROR (case 77, now on the Recorder,
  so that its value is played back); nothing is checked before the first
  record, so a comparator not written yet is met when it checks a real value
  (case 79);
- an in/out parameter's way in written as a form with a `compare` of its
  own: a C string by `std::strcmp` in C++ (`Kinds::advance`), a list of
  numbers by the code's own `close_lists` in Python (`Kinds.double`); in
  `calls` the Recorder passes its own copy, which the way in's `compare`
  accepts (cases 61 and 64 to 66) and rejects when it differs (case 98);
- C++: a name bound by a `set` with an exact `expected` stands for the
  recorded value, made in place by the generated code, so nothing of the
  run's is copied: a `Named`, holding a `std::string`, passed by name to a
  `const Named&` (by reference, nothing copied) and inside a value (copied
  into the braced list, as the program would copy it); before, Replay kept
  no copy of a type it couldn't copy safely, and passing one by name was an
  ERROR (case 61). A value a `compare` or `epsilon` checks still binds the
  run's own value, which may differ from the recorded one.

Stage 3e covers what stage 3d left, and the user's decisions of 2026-12-28:

- the rest of `new[]` (C++, Shop, cases 92 to 94): `new Tagged[2]{...}`,
  whose element type has a destructor of its own, so the allocation keeps a
  count before the elements; `new Plain[2]`, each element made by its
  default constructor, which GCC and Clang call from the code under test and
  MSVC from its runtime's vector constructor iterator (Replay listens to the
  iterators too, and takes an element their call constructs for a `new[]`'s
  when the iterator was called from the frame that called the `operator
  new[]`); a class's own `operator new[]`, and an aligned one;
- a `std::unique_ptr` whose deleter is a function, played back from `from`
  (C++, Shop);
- no `teardown` after an ERROR found mid-run (case 99);
- Replay's own top-level calls to functions other records name in `calls`,
  which their hooks let through, while the calls made inside them are
  matched (case 100);
- a virtual function, named by the override that runs, found by its symbol:
  every hooked C++ member function is now found by symbol, since a pointer
  to a virtual one holds a vtable offset or a thunk's address (cases 101 to
  103);
- identifiers with operators, a conversion function, a class template and a
  function template (C++, Shelf on Slots, cases 104 to 107);
- a check that changes what the code under test sees: the controller runs a
  recording that has check calls again with `REPLAY_CHECKS=0`, and runs that
  end differently are FAIL `check_side_effect` (case 108);
- a callable passed by value, `{"copied": "cmp"}`, whose calls on its copy the
  recording lists under `cmp` (cases 109 and 110);
- a record's own `check`, made once its call has returned, on any name: the
  user's Stack example, on the C++ Shelf and the Python Stack, whose `peek`
  reads through a dependency without the recording listing those calls, and
  is skipped while that dependency is a skeleton (cases 111 to 113);
- characters written only with their type, `{"type": "char", "value": "a"}`
  (C++): a bare string or number where one goes is an ERROR, as are two
  characters and one a `char` can't hold, and a failure report writes a
  character the same way (cases 73 and 114 to 117);
- a `set` on what a free function returns by value (C++, Maker): with MSVC a
  small plain aggregate comes back in registers, so it is bound at its first
  use, and a class with a copy constructor of its own comes back through a
  hidden pointer on every ABI, so a call on another object is caught (cases
  118 to 120);
- `note` in place of `description`;
- Windows on arm64 (a `windows-11-arm` job), with a probe of MSVC's arm64
  ABI (`probes/msvc-arm64/`): a member function's hidden return pointer in
  `x1`, a free function's in `x8` or `x0`; `longjmp` unwinds there, and with
  its `Frame` zeroed it runs the destructors and then crashes, so on Windows
  the signal now jumps back with `RtlRestoreContext` to a context
  `RtlCaptureContext` captured, which restores the registers without
  unwinding, with MSVC and MinGW alike;
- GCC: both views built with `-fno-ipa-stack-alignment`, since GCC otherwise
  calls a function it has compiled in the same file with only the stack
  alignment that function needs, and the hook that replaces it needs the
  ABI's (Shelf's `push` calling Slots' `operator[]`, cases 105 and 112).

Stage 3f replaces the C++ engine's rules written per toolchain with facts it
measures (the user's "Rosetta Stone", 2026-12-28), and follows the user's
decision of 2026-12-29 on `teardown`:

- calibration (`cpp/replay/calibrate.cpp`, `calibrate.py`): each view's
  build compiles Replay's calibration program with the view's compiler and
  flags and runs its probe groups, each in a process of its own, before it
  compiles the runner, with the facts measured in a header
  (`replay_calibration_<view>.h`): where a class returned by value arrives,
  how a by-value class argument comes and who destroys it, whether a call
  within a file keeps the ABI's stack alignment, and which way back for the
  not-implemented signal skips the destructors of the frames it leaves. The
  probe classes have every kind `replay_abi.hpp` tells apart, at every size
  from 1 to 72 bytes and four larger ones, in variants that differ only by
  what C++'s traits can't show (such as an empty base; members all floats, doubles,
  long doubles or 16-byte vectors, for results and arguments alike; long
  longs, for results); where variants disagree, the kind and size are
  unsettled: a result
  is bound at its first use, and a hook takes a by-value argument of a kind
  whose copy and move constructors are trivial as its bytes, the way a class
  of integers comes, checked on the recording's own class (below); a
  function taking any other unsettled class by value can't be hooked. Where
  calls within a file arrive misaligned,
  the hooks realign their stack;
- the facts are kept in `cpp/replay/.calibration/`, by a fingerprint of the
  toolchain, the view and Replay's C++ sources, so each toolchain is measured
  once; a fact that differs from the last calibration of the same compiler
  and target is reported;
- the implementation view's calibration ends with Replay's self-check
  (`cpp/replay/selfcheck/`): a recording on Replay's own probe classes, run
  in that view with the facts just measured, which checks names with
  operators and templates, every kind of `new`, results bound through the
  register measured, and a played-back call taking a class with a destructor
  by value;
- a fact Replay needs that doesn't hold, with no fallback, or a self-check
  that doesn't pass, makes the build an ERROR `platform_check_failed`; each
  C++ result names the calibration its view was built with;
- `teardown` runs only after a PASS: a FAIL leaves the code under test in as
  unknown a state as an ERROR (case 13);
- the signal's mark is a `setjmp` on every platform (2026-12-29, the user:
  "It being simpler should make it less likely to fail when running the
  Calibration"): on Windows the jump back is
  `RtlRestoreContext` given a `STATUS_LONGJUMP` record pointing at the jump
  buffer, which, as Microsoft's page for it says, copies the state `setjmp`
  saved into the context before restoring it, without unwinding (calibration
  calls it `restore`, and `longjmp` the other). It replaces stage 3e's context
  captured with `RtlCaptureContext`. MSVC's own `longjmp` unwinds, as
  Microsoft documents; on arm64 it always calls `RtlUnwind`, with the jump
  buffer's `Frame` as the frame to unwind to, so a zero `Frame` asks for an
  exit unwind past `setjmp`'s frame, the crash of stage 3e; on x64 it skips
  the unwind only when `Frame` is zero and no CET shadow stack is active
  (`probes/msvc-arm64/`, which disassembles both);
- a register a result probe found is checked by writing through it
  (2026-12-30, the user: "Yes, do those checks"): a third call writes a
  marker through it as the probe returns, which must reach the caller's
  local; one that held the address by chance fails, since the caller then
  copies the result over it, and that is ERROR `platform_check_failed` (case
  125, with `REPLAY_CALIBRATION_FAKE_PROBE`);
- the facts are checked on the recording's own types too, before the first
  record of an implementation run: for each class a hooked function returns
  by value, a probe returning that very class, `T local = f();`, which jumps
  back as soon as it's entered, so nothing of the code under test runs; a
  fact that doesn't hold for the type is ERROR `platform_check_failed`
  naming it (case 126; the self-check's own run does this first, so case
  124's faked fact is now refused there);
- by-value arguments are checked the same way, per class: for each class
  whose copy and move constructors are trivial that a hook takes by value,
  a probe taking that very class is passed one made of a byte pattern, not
  built, and jumps back as soon as it's entered, so none of the class's code
  runs, not even its destructor; the probe sees whether the first argument
  register holds the pattern (in place) or the address of a copy of it on
  the caller's stack (by address). A class that comes another way than the
  hook takes it, such as in floating-point registers where the hook takes
  integer ones, is ERROR `platform_check_failed` naming it, and only then
  (case 129, Token's fact faked with `REPLAY_CALIBRATION_FAKE`);
- a name a result comes back to with no pointer to it is bound at its first
  use: the receiver of a call on it, as before, and now also an argument
  that refers to it (a reference or a pointer) or the source of a copy or
  move of it (case 127); a by-value argument is a copy, so it still can't
  bind it, a FAIL `argument_mismatch` that says so (case 128).

Stage 3g covers REPLAY.md's deterministic case of concurrent code: a Worker
that calls its Calc, and a callback it's given, on threads it starts and
waits for (cases 131 to 135):

- a call made on a joined `std::thread` or `threading.Thread`, one on
  `std::async`'s thread or a thread pool's, its result waited for, and a
  callback called on a joined thread, each matched as on the code under
  test's own thread (case 132), and played back there while `Calc` is a
  skeleton (case 133);
- the signal on a worker thread with no hook there, at the surface: a FAIL
  `not_implemented` (case 134). C++ jumps back only to a mark of the
  signal's own thread, and one with no mark reports the FAIL itself; before,
  it jumped to the main thread's mark, and the program died of a stack
  overflow. Python's exception hook for the run makes it the FAIL;
- a failure on a worker thread (case 135): Python keeps the first failure,
  and the call waiting for the thread stops once it returns; before, both
  cases reported the `IndexError` the waiting call met instead.

A `std::shared_ptr`'s deleter, tentatively (the user, 2026-12-31: "Not sure
but try it for now"; C++ only, cases 136 to 140): its type doesn't show its
deleter, so `from` can't be required, as for a `std::unique_ptr` with one,
but may be given. Played back with `from`, the `std::shared_ptr` comes from
the function it names, deleter and all (case 137); without it, Replay builds
the object, which `delete` frees, so code that relies on the real deleter
gets another answer (case 138). A real one Replay receives is held, and its
deleter runs, at the end of the run (case 140).

A C++17 aggregate with a base (cases 141 and 142): `Trio`, a `LongPair` and a
third `long long`, returned by value from a free function. C++'s traits count
it with plain aggregates, but MSVC returns a class as C++14 counted
aggregates, which had no bases: calibration's probe of the kind with a base
gets a hidden pointer where the plain one doesn't, so with MSVC that kind is
unsettled at 24 bytes and the Trio is bound at its first use; on Linux and
MinGW through its pointer, and on macOS at first use too, as for doubles.

MinGW: every case builds and runs with MSYS2's MinGW-w64 GCC and Clang, in
CI (a `windows-latest` job each) and locally. Put `C:\msys64\mingw64\bin`
(GCC) or `C:\msys64\clang64\bin` (Clang) first on `PATH`, set
`CMAKE_GENERATOR=Ninja` (for the cases built through `build.py`) and
`CXX=g++` or `CXX=clang++`, and build the case graph with
`-DREPLAY_LANGS=cpp` (see the end of this file).

- Function names come from the executable's own COFF symbol table, which
  GNU ld keeps, and lld when it writes no PDB, with their Itanium names,
  parameters and all.
  DbgHelp doesn't read it, and finds GCC's functions only through CodeView,
  which GCC 15 and 16 can't write for code using an enum with no
  enumerators, such as an aligned `new`'s `std::align_val_t`.
- A MinGW program can't link frida-gum's devkit, which is built with MSVC,
  but it can call frida-gum's C functions in a DLL built from the devkit
  with MSVC: `build.py` builds `fridashim.dll` once, with the exports
  `cpp/replay/fridashim.def` lists, using the MSVC that `vswhere` finds,
  and CMake links the implementation view to it (`FRIDA_SHIM` names a DLL
  built elsewhere).
- MinGW's ABI, measured with both compilers: a class comes back through a
  hidden pointer unless it's trivial for calls and of 1, 2, 4 or 8 bytes,
  from a member function too, and that pointer comes in `rcx`, before
  `this` (MSVC: always, for a member function, with `this` first); by-value
  arguments follow the Itanium rules, as on Linux; the global `operator new`
  is the C++ runtime DLL's export; and the C runtime's `longjmp` runs no
  destructors, whether or not the jump buffer's `Frame` is zeroed (since
  stage 3e the signal jumps with `RtlRestoreContext` there too, as with
  MSVC).

Each case runs one recording in one view against one code state: the code
under test (`<lang>/src/`) with `<lang>/stages/<state>/` laid over it.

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
| 10 | written | stack-bad-name | implementation | ERROR: Python `unknown_name`; C++ `map_build_failed`, since the generated map doesn't compile |
| 11 | array-skeleton / written | array | surface | FAIL `not_implemented` / PASS |
| 12 | broken | stack | both | INCOMPLETE |
| 13 | cases 1 to 5 | | | `init`'s setup ran, and its teardown after a PASS only (since stage 3f; before, after a FAIL too) |
| 14 | written | | production | Python: Replay neither importable nor loaded. C++: no Replay or frida-gum code in the binary |
| 15 | written | stack-extra-call | implementation | FAIL `unexpected_call`, interaction 2, call 1 |
| 16 | written | stack-wrong-function | implementation | FAIL `call_mismatch`, interaction 2, call 1 |
| 17 | written | stack-wrong-receiver | implementation | FAIL `receiver_mismatch`, interaction 3, call 1 |
| 18 | stack-scratch | stack-scratch | implementation | FAIL `member_mismatch`, interaction 1 |
| 19 | array-throws | stack | surface / implementation | FAIL `unexpected_exception`, interaction 4 / and `call: "result"` |
| 20 | written | stack-bad-setup | surface | ERROR `setup_failed` |
| 21 | written | stack-bad-teardown | surface | ERROR `teardown_failed` |
| 22 | written | stack-malformed | surface | ERROR `invalid_recording` |
| 23 | init-broken | stack | surface | INCOMPLETE: the init file, one of the imports, doesn't parse (Python `parse_failed`) or compile (C++ `import_build_failed`) |
| 24 | written | pool | surface | PASS, one check run |
| 25 | check-fails | pool | surface | FAIL `result_mismatch`, interaction 2, check 1 |
| 26 | empty-wrong | pool | surface | FAIL `exception_mismatch`, interaction 4 |
| 27 | never-empty | pool | surface | FAIL `missing_exception`, interaction 4 |
| 28 | written | client | surface | PASS |
| 29 | written | client | implementation | PASS, every call real; copies and moves confirmed, checks run |
| 30 | pool-skeleton | client | implementation | PASS, the Pool's and Connection's calls played back, an exception too |
| 31 | pool-skeleton | client | surface | FAIL `not_implemented`, `actual.fn` the Pool's take |
| 32 | attach-wrong | client | implementation | FAIL `copy_mismatch`, interaction 5, call 1 |
| 33 | empty-wrong | client | implementation | FAIL `exception_mismatch`, interaction 8, call 1 |
| 34 | never-empty | client | implementation | FAIL `missing_exception`, interaction 8, call 1 |
| 35 | written | client-move (Python), client-set (C++) | implementation | Python: ERROR `invalid_recording`, a move. C++: FAIL `member_mismatch`, interaction 3, since `connect()` moves where the recording says `set` |
| 36 | connection-skeleton | pool | surface | FAIL `not_implemented`, `actual.fn` the Connection's send, named as the recording names it (C++: `std::string`, not its demangled spelling); the check skipped |
| 37 | connect-skeleton | client | surface | FAIL `not_implemented`, `actual.fn` the Client's connect (C++: without GCC's `[abi:cxx11]` tag) |
| 38 | written | keeper | surface | PASS |
| 39 | written | keeper | implementation | PASS, every call real: a member and locals bound in place, out parameters checked |
| 40 | pool-skeleton | keeper | implementation | PASS, played back: objects returned by value bound, out parameters written, an exception by type (C++) |
| 41 | keeper-assigns | keeper | implementation | FAIL `member_mismatch`, interaction 2: the member isn't the object returned |
| 42 | number-wrong | keeper | implementation | C++ only: FAIL, interaction 5, `call: "result"`: `receiver_mismatch` with MSVC (bound by address), `result_mismatch` elsewhere (bound at first use) |
| 43 | fill-wrong | keeper | implementation | FAIL `out_mismatch`, `call: 1` |
| 44 | written | pool-out | surface | PASS: out parameters at the top level |
| 45 | fill-wrong | pool-out | surface | FAIL `out_mismatch` |
| 46 | written | meter | surface | PASS: the Values forms |
| 47 | written | gauge | surface | PASS |
| 48 | written | gauge | implementation | PASS, every call real |
| 49 | meter-skeleton | gauge | implementation | PASS, typed values played back |
| 50 | meter-wrong | meter | surface | FAIL `result_mismatch`: Python a list where the type says tuple, C++ a ratio outside `epsilon` |
| 51 | take-subclass | pool | surface | Python only: FAIL `result_mismatch`, a subclass where `type` says Connection |
| 52 | written | borrower | surface | PASS |
| 53 | written | borrower | implementation | PASS, every call real; the copy and the move confirmed; `new` told from plain (C++) |
| 54 | depot-skeleton | borrower | implementation | PASS, the Depot's calls played back: pointer and smart-pointer results, `null` for a null pointer |
| 55 | open-skeleton | borrower | implementation | PASS: a written function whose callee isn't written is played back; C++'s noexcept `port()` too |
| 56 | open-skeleton | borrower | surface | FAIL `not_implemented`: C++ the noexcept `port()`, Python `open()` |
| 57 | lend-moves (C++), lend-shares (Python) | borrower | implementation | FAIL `copy_mismatch`, interaction 3, `call: 1` |
| 58 | written | depot | surface | PASS: copies and moves into by-value parameters at the top level, pointer results |
| 59 | find-wrong | depot | surface | FAIL `result_mismatch`: an object where the recording says `null` |
| 60 | new-plain | borrower | implementation | C++ only: FAIL `call_mismatch`, interaction 12: a plain construction where the recording says `new` |
| 61 | written | kinds | surface | PASS: values of every kind made and checked, C strings, a bound, a range and an in/out parameter by `compare`, enumerators and `std::nullopt` by `symbol`, names inside values, a `long double` (C++), an in/out parameter's way in by a `compare` of its own (Python: names through `import kinds`) |
| 62 | tag-wrong | kinds | surface | FAIL `result_mismatch`: C++ interaction 9, reported as `{"type": "rt::string_view"}`; Python interaction 2 |
| 63 | counts-wrong | kinds | surface | C++ only: FAIL `result_mismatch`, interaction 15, the map reported as JSON |
| 64 | written | recorder | surface | PASS |
| 65 | written | recorder | implementation | PASS, every call real: each argument checked by the generated code, or by `compare` |
| 66 | kinds-skeleton | recorder | implementation | PASS, every value played back from the generated code, and an exception of the code's own type |
| 67 | kinds-skeleton | recorder | surface | FAIL `not_implemented`, interaction 3 |
| 68 | args-wrong | recorder | implementation | FAIL `argument_mismatch`: C++ interaction 10, Python 3, `call: "result"` |
| 69 | written | kinds-explicit | surface | C++ only: ERROR `map_build_failed`: a plain value where only an explicit constructor makes one |
| 70 | written | kinds-opaque | surface | C++ only: ERROR `map_build_failed`: a value of a type with no `operator==` checked |
| 71 | written | kinds-bad-import | surface | ERROR `invalid_recording`: an import that isn't an include or import statement |
| 72 | written | kinds-missing-import | surface | C++: INCOMPLETE `import_build_failed`; Python: ERROR `import_failed` |
| 73 | written | kinds-bad-char | surface | C++ only: ERROR `invalid_recording`: a bare string where a `char` goes (two characters until stage 3e) |
| 74 | written | kinds-compare-wrong | surface | FAIL `result_mismatch`, interaction 2: a `compare` that fails (C++ `std::strcmp`, Python `math.isclose`) |
| 75 | written | kinds-bad-symbol | surface | ERROR `invalid_recording`: a `symbol` that is an expression, not a name |
| 76 | written | kinds-range-wrong | surface | FAIL `result_mismatch`, interaction 2, `compare: 2`: the second bound of a range fails |
| 77 | kinds-skeleton / written | kinds-self-conflict | implementation | ERROR `invalid_recording` / PASS: played back, the recording's own value fails its `compare`; called for real, the `compare` checks the real value |
| 78 | written | kinds-comparator | surface | PASS: a comparator of the code's own |
| 79 | comparator-skeleton | kinds-comparator | surface | FAIL `not_implemented`, interaction 2, `actual.fn` the comparator: it can't be played back |
| 80 | written | geo | surface | PASS: by-value results bound and called on, an abstract result, by-value arguments |
| 81 | written | plan | surface | PASS |
| 82 | written | plan | implementation | PASS, every call real: a Vec3 bound at first use on arm64; no argument copied or destroyed beyond an unhooked call (C++) |
| 83 | geo-skeleton | plan | implementation | PASS, Geo's calls played back: a Square built for an abstract Shape, by-value arguments destroyed once |
| 84 | geo-skeleton | plan | surface | FAIL `not_implemented`, interaction 3 |
| 85 | geo-skeleton | plan-abstract-untyped | implementation | ERROR `invalid_recording`: an abstract result played back with no `type` |
| 86 | written | chooser | surface | PASS: a function and a callable object passed in, a free function under test |
| 87 | written | chooser | implementation | PASS, every call real: the callbacks' calls checked |
| 88 | callbacks-skeleton | chooser | implementation | PASS, the callbacks' calls played back from the recording |
| 89 | callbacks-skeleton | chooser | surface | FAIL `not_implemented`, interaction 3, `actual.fn` the free function `less` |
| 90 | written | chooser-value | surface / implementation | PASS: a callable built from its type, a free function at the top level |
| 91 | written | chooser-bad-function | surface | ERROR `invalid_recording`: a function value naming no such function (C++: parameters that differ from the type's) |
| 92 | written | shop | surface | C++ only: PASS |
| 93 | written | shop | implementation | C++ only: PASS, every call real: every kind of `new` and `new[]` and a plain construction named as recorded |
| 94 | shop-deps-skeleton | shop | implementation | C++ only: PASS, the dependencies' calls played back; the Conn from `make_conn`, freed by its own deleter |
| 95 | shop-deps-skeleton | shop | surface | C++ only: FAIL `not_implemented`, interaction 3 |
| 96 | written | shop-wrong-new | implementation | C++ only: FAIL `call_mismatch`, interaction 3, call 1: a `new[]` where the recording says `new` |
| 97 | shop-deps-skeleton | shop-no-from | implementation | C++ only: ERROR `invalid_recording`: a deleter of its own played back with no `from` |
| 98 | inout-wrong | recorder | implementation | FAIL `argument_mismatch`: C++ interaction 28, Python 13, call 1: an in/out parameter's way in fails its own `compare` |
| 99 | written | stack-unbound | surface | ERROR `invalid_recording`: a name used before it's bound, found mid-run; setup ran, teardown didn't |
| 100 | written | stack-direct | implementation | PASS: Replay's own calls to functions other records name in `calls` |
| 101 | written | plan-virtual | implementation | PASS: a virtual function named by the override that runs |
| 102 | sides-skeleton | plan-virtual | implementation | PASS, the override played back |
| 103 | sides-skeleton | plan-virtual | surface | FAIL `not_implemented`, interaction 3, `actual.fn` the override |
| 104 | written | shelf | surface | C++ only: PASS: operators and templates in identifiers |
| 105 | written | shelf | implementation | C++ only: PASS, every call real |
| 106 | slots-skeleton | shelf | implementation | C++ only: PASS, the operators and the templates' functions played back |
| 107 | slots-skeleton | shelf | surface | C++ only: FAIL `not_implemented`, interaction 2, `actual.fn` `Slots::operator[](int)` |
| 108 | check-changes | pool | surface | FAIL `check_side_effect`, interaction 3: with checks a `result_mismatch`, without them a PASS |
| 109 | written | chooser-copy | implementation | PASS: a callable passed as a copy, its calls listed under the original |
| 110 | callbacks-skeleton | chooser-copy | implementation | PASS, those calls played back |
| 111 | written | shelf-check (C++), stack-check (Python) | surface | PASS: a record's own checks, 4 run |
| 112 | written | shelf-check, stack-check | implementation | PASS: `peek`'s calls into its dependency aren't listed |
| 113 | slots-skeleton (C++), array-skeleton (Python) | shelf-check, stack-check | implementation | PASS: the check through the skeleton skipped (3 run, 1 skipped) |
| 114 | written | kinds-bare-number | surface | C++ only: ERROR `invalid_recording`: a bare number where a `char` goes, in a result |
| 115 | written | kinds-two-chars | surface | C++ only: ERROR `invalid_recording`: two characters in a `char` |
| 116 | written | kinds-wide-in-char | surface | C++ only: ERROR `invalid_recording`: a character a `char` can't hold |
| 117 | written | kinds-char-wrong | surface | C++ only: FAIL `result_mismatch`, the actual `char` reported as `{"type": "char", "value": "b"}` |
| 118 | written | maker | implementation | C++ only: PASS: free functions' by-value results bound, at first use or through the hidden pointer |
| 119 | maker-skeleton | maker | implementation | C++ only: PASS, the free functions played back |
| 120 | maker-other | maker | implementation | C++ only: FAIL `receiver_mismatch`, interaction 3, call 2: another `Wrapped` asked |
| 121 | | | implementation | C++ only: the facts calibration measured, as REPLAY.md documents them for this toolchain |
| 122 | written | shelf-check | implementation | C++ only: PASS built without `-fno-ipa-stack-alignment`; with GCC on x86-64 Linux, calibration makes the hooks realign |
| 123 | written | stack | implementation | C++ only, the signal's way back limited to `longjmp`: with MSVC ERROR `platform_check_failed`, since it runs destructors; elsewhere PASS |
| 124 | written | stack | implementation | C++ only, a wrong fact put in by hand (`REPLAY_CALIBRATION_FAKE`): ERROR `platform_check_failed`, the self-check failing |
| 125 | written | stack | implementation | C++ only, a register the probes are made to claim (`REPLAY_CALIBRATION_FAKE_PROBE`, the one `this` comes in): ERROR `platform_check_failed`, the marker written through it not reaching the caller's object |
| 126 | written | maker | implementation | C++ only, where `Wrapped` from a free function lands faked after calibration's check: ERROR `platform_check_failed` before the first record, naming `Wrapped` |
| 127 | written | maker-first-use | implementation | C++ only: PASS, a name bound at its first use: a reference, a pointer, the source of a copy |
| 128 | written | maker-first-copy | implementation | C++ only: FAIL `argument_mismatch`, interaction 2, call 2: a name's first use a by-value argument |
| 129 | written | plan | implementation | C++ only, how `Token` comes by value faked to the opposite of what calibration measured: ERROR `platform_check_failed` before the first record, naming `Token` |
| 130 | written | kinds-bad-use | surface | ERROR `invalid_recording`: a `compare` argument `{"use": "expect"}`, which is none of `actual`, `expected` and `value` |
| 131 | written | worker | surface | PASS: calls on threads the Worker starts and waits for |
| 132 | written | worker | implementation | PASS: the calls on the worker threads matched, three real |
| 133 | calc-skeleton | worker | implementation | PASS: two calls played back on the worker threads, one real |
| 134 | calc-skeleton | worker | surface | FAIL `not_implemented`, interaction 4: the signal on a worker thread with no hook there |
| 135 | worker-wrong | worker | implementation | FAIL `argument_mismatch`, interaction 4, call 1: a wrong argument on the worker thread |
| 136 | written | shop-shared | implementation | C++ only: PASS, a `std::shared_ptr` with a deleter of its own, real |
| 137 | shop-deps-skeleton | shop-shared | implementation | C++ only: PASS, played back from `make_shared_conn` (`from`), whose deleter frees the Conn |
| 138 | shop-deps-skeleton | shop-shared-plain | implementation | C++ only: FAIL `result_mismatch`, interaction 3, "expected 105, got 5": no `from`, so Replay's own Conn, freed by `delete` |
| 139 | written | shop-shared-plain | implementation | C++ only: PASS, the same recording with the call real |
| 140 | written | shop-shared-held | implementation | C++ only: PASS, a real `std::shared_ptr` with its deleter held by Replay to the end of the run |
| 141 | written | maker-base | implementation | C++ only: PASS, a C++17 aggregate with a base returned by value, bound through its pointer or at first use as calibration found |
| 142 | maker-skeleton | maker-base | implementation | C++ only: PASS, the same played back, built as `Trio{{2, 3}, 4}` |

## Running the cases

The cases are one build (`CMakeLists.txt`, 2026-12-30; before, `run_cases.py`
ran them one at a time, then in a pool of processes): every case's result is a
file the build makes, so the build tool runs the cases in parallel and does
what they share once.

```text
cmake -S replay-proof -B build -G Ninja [-DREPLAY_LANGS=cpp|python]
cmake --build build --target check
```

`REPLAY_LANGS` defaults to both languages; C++ needs a compiler CMake finds
(`CXX`, or `-DCMAKE_CXX_COMPILER=cl` in Visual Studio's developer
environment), Python only Python. `check` prints every case and `N of N cases
as expected`, writes `results-<lang>-<os>.json`, and fails if any case isn't
as expected.

- The cases are data: `harness/cases-<lang>.jsonl`, one case a line, its
  expected result fields (`status` PASS unless given), and overrides for the
  few that differ by toolchain (`harness/cases.py` describes the format).
- C++, built by the graph (`harness/cpp.cmake`): each code state's code is
  compiled once, and Replay's engine and the toolchain's calibration once per
  view; each case compiles only its runner, with the header generated from
  its recording, links, and runs.
- Run through its recording's own `build` and `run` commands, in a working
  copy of its own, as REPLAY.md's controller protocol says: every Python case,
  and the 22 C++ cases whose build is what they test (a build that fails, a
  recording the generator rejects, calibration's own switches).
- `harness/controller.cmake` runs a node (a case's executable, a recording's
  commands, the production check, a calibration) and writes what it did
  beside the node's output; it always ends well, and `harness/judge.py`
  judges the outputs: the result against the command's exit status, as the
  controller protocol says, the run without check calls, the expected fields
  and init's markers.

Measured in CI (the slowest job each): one at a time, about an hour; four at a
time (run 52680775478), about 25 minutes; as one build (runs 52697149633 and
52699328938, the prototype of this), about 14 minutes.
