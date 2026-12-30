"""Runs the Replay proof's cases for one language and prints a summary.

Usage: python run_cases.py <python|cpp> [--view surface|implementation] [--jobs <n>]

Each case builds a fresh working copy of the code under test (the language's
src/ with one stages/<state>/ laid over it), runs one recording in one view
through controller.py, and compares chosen result fields with the expected
outcome. Cases run <n> at a time, by default one per CPU; each has its own
working copy, and its result is kept apart until all are done. Exits 1 if any
case doesn't match. Writes every result, in the cases' order, to
results-<language>-<os>.json beside this script.
"""

import concurrent.futures
import json
import os
import platform
import shutil
import subprocess
import sys
import tempfile

import controller

HERE = os.path.dirname(os.path.abspath(__file__))


class Prefix(str):
  """An expected string that the actual one need only start with."""


class Contains(str):
  """An expected string that the actual one need only contain."""


# C++ builds with MSVC on Windows unless CXX names another compiler, such as MinGW's.
MSVC = os.name == 'nt' and not os.environ.get('CXX')
MINGW = os.name == 'nt' and bool(os.environ.get('CXX'))
GCC = os.path.basename(os.environ.get('CXX', '')).startswith('g++')  # Ubuntu's, macOS's g++-14, MinGW's
ARM64 = platform.machine().lower() in ('arm64', 'aarch64')


# name, code state, recording, view, expected fields ('a.b' looks inside),
# and whether init's marker files are checked afterwards: True for setup's,
# and teardown's exactly when the case expects a PASS, since teardown runs
# only after one; or 'no-teardown' for setup's alone, after an ERROR found
# mid-run
PY_CASES = [
  ('1 surface, all written', 'written', 'stack', 'surface',
   {'status': 'PASS', 'verified': 5}, True),
  ('2 implementation, all written', 'written', 'stack', 'implementation',
   {'status': 'PASS', 'verified': 10, 'real_calls': 5, 'played_back': 0}, True),
  ('3 implementation, Array a skeleton', 'array-skeleton', 'stack', 'implementation',
   {'status': 'PASS', 'real_calls': 1, 'played_back': 4}, True),
  ('4 surface, Array a skeleton', 'array-skeleton', 'stack', 'surface',
   {'status': 'FAIL', 'reason': 'not_implemented', 'interaction': 2,
    'actual.fn': 'Array.set'}, True),
  ('5 surface, Stack.pop a skeleton', 'pop-skeleton', 'stack', 'surface',
   {'status': 'FAIL', 'reason': 'not_implemented', 'interaction': 4,
    'actual.fn': 'Stack.pop', 'stack.0.function': 'Stack.pop'}, True),
  ('6 implementation, Array.get wrong', 'array-wrong', 'stack', 'implementation',
   {'status': 'FAIL', 'reason': 'result_mismatch', 'interaction': 4, 'call': 'result'},
   False),
  ('7 implementation, wrong argument recorded', 'written', 'stack-wrong-arg', 'implementation',
   {'status': 'FAIL', 'reason': 'argument_mismatch', 'interaction': 2, 'call': 1,
    'stack.0.function': 'Stack.push'}, False),
  ('8 implementation, recorded call never made', 'written', 'stack-missing', 'implementation',
   {'status': 'FAIL', 'reason': 'missing_call', 'interaction': 2, 'call': 2}, False),
  ('9a surface, buffering Stack', 'stack-buffered', 'stack', 'surface',
   {'status': 'PASS'}, False),
  ('9b implementation, buffering Stack', 'stack-buffered', 'stack', 'implementation',
   {'status': 'FAIL', 'reason': 'missing_call', 'interaction': 2, 'call': 1}, False),
  ('10 implementation, misspelt function', 'written', 'stack-bad-name', 'implementation',
   {'status': 'ERROR', 'reason': 'unknown_name'}, False),
  ('11a Array contract, skeleton', 'array-skeleton', 'array', 'surface',
   {'status': 'FAIL', 'reason': 'not_implemented', 'interaction': 2,
    'actual.fn': 'Array.set'}, False),
  ('11b Array contract, written', 'written', 'array', 'surface',
   {'status': 'PASS', 'verified': 5}, False),
  ('12a surface, unparsable Stack', 'broken', 'stack', 'surface',
   {'status': 'INCOMPLETE'}, False),
  ('12b implementation, unparsable Stack', 'broken', 'stack', 'implementation',
   {'status': 'INCOMPLETE'}, False),
]

CPP_CASES = [
  ('1 surface, all written', 'written', 'stack', 'surface',
   {'status': 'PASS', 'verified': 5}, True),
  ('2 implementation, all written', 'written', 'stack', 'implementation',
   {'status': 'PASS', 'verified': 10, 'real_calls': 5, 'played_back': 0}, True),
  ('3 implementation, Array a skeleton', 'array-skeleton', 'stack', 'implementation',
   {'status': 'PASS', 'real_calls': 1, 'played_back': 4}, True),
  ('4 surface, Array a skeleton', 'array-skeleton', 'stack', 'surface',
   {'status': 'FAIL', 'reason': 'not_implemented', 'interaction': 2,
    'actual.fn': 'Array::set(int, int)'}, True),
  ('5 surface, Stack::pop a skeleton', 'pop-skeleton', 'stack', 'surface',
   {'status': 'FAIL', 'reason': 'not_implemented', 'interaction': 4,
    'actual.fn': 'Stack::pop()', 'stack.0.function': 'Stack::pop()'}, True),
  ('6 implementation, Array::get wrong', 'array-wrong', 'stack', 'implementation',
   {'status': 'FAIL', 'reason': 'result_mismatch', 'interaction': 4, 'call': 'result'},
   False),
  ('7 implementation, wrong argument recorded', 'written', 'stack-wrong-arg', 'implementation',
   {'status': 'FAIL', 'reason': 'argument_mismatch', 'interaction': 2, 'call': 1,
    'stack.0.function': 'Stack::push(int)'}, False),
  ('8 implementation, recorded call never made', 'written', 'stack-missing', 'implementation',
   {'status': 'FAIL', 'reason': 'missing_call', 'interaction': 2, 'call': 2}, False),
  ('9a surface, buffering Stack', 'stack-buffered', 'stack', 'surface',
   {'status': 'PASS'}, False),
  ('9b implementation, buffering Stack', 'stack-buffered', 'stack', 'implementation',
   {'status': 'FAIL', 'reason': 'missing_call', 'interaction': 2, 'call': 1}, False),
  # The map generated from the recording names the misspelt function, so it doesn't compile.
  ('10 implementation, misspelt function', 'written', 'stack-bad-name', 'implementation',
   {'status': 'ERROR', 'reason': 'map_build_failed'}, False),
  ('11a Array contract, skeleton', 'array-skeleton', 'array', 'surface',
   {'status': 'FAIL', 'reason': 'not_implemented', 'interaction': 2,
    'actual.fn': 'Array::set(int, int)'}, False),
  ('11b Array contract, written', 'written', 'array', 'surface',
   {'status': 'PASS', 'verified': 5}, False),
  ('12a surface, Stack doesn\'t compile', 'broken', 'stack', 'surface',
   {'status': 'INCOMPLETE'}, False),
  ('12b implementation, Stack doesn\'t compile', 'broken', 'stack', 'implementation',
   {'status': 'INCOMPLETE'}, False),
]

# The remaining failure reasons, the same in both languages.
FAILURE_CASES = [
  ('15 implementation, a call the recording lacks', 'written', 'stack-extra-call', 'implementation',
   {'status': 'FAIL', 'reason': 'unexpected_call', 'interaction': 2, 'call': 1}, False),
  ('16 implementation, another function recorded', 'written', 'stack-wrong-function', 'implementation',
   {'status': 'FAIL', 'reason': 'call_mismatch', 'interaction': 2, 'call': 1}, False),
  ('17 implementation, another object recorded', 'written', 'stack-wrong-receiver', 'implementation',
   {'status': 'FAIL', 'reason': 'receiver_mismatch', 'interaction': 3, 'call': 1}, False),
  ('18 implementation, member bound to a scratch Array', 'stack-scratch', 'stack-scratch', 'implementation',
   {'status': 'FAIL', 'reason': 'member_mismatch', 'interaction': 1}, False),
  ('19a surface, the Array\'s get throws', 'array-throws', 'stack', 'surface',
   {'status': 'FAIL', 'reason': 'unexpected_exception', 'interaction': 4}, False),
  ('19b implementation, the Array\'s get throws', 'array-throws', 'stack', 'implementation',
   {'status': 'FAIL', 'reason': 'unexpected_exception', 'interaction': 4, 'call': 'result'}, False),
  ('20 surface, setup throws', 'written', 'stack-bad-setup', 'surface',
   {'status': 'ERROR', 'reason': 'setup_failed'}, False),
  ('21 surface, teardown throws', 'written', 'stack-bad-teardown', 'surface',
   {'status': 'ERROR', 'reason': 'teardown_failed'}, False),
  ('22 surface, a malformed recording line', 'written', 'stack-malformed', 'surface',
   {'status': 'ERROR', 'reason': 'invalid_recording'}, False),
  ('23 surface, the imported init file doesn\'t compile', 'init-broken', 'stack', 'surface',
   {'status': 'INCOMPLETE'}, False),
]

# Stage 2: a Client on a Pool of Connections: returned objects, check, copy
# and move, and exceptions, real and played back.
PY_STAGE2 = [
  ('24 Pool contract, written', 'written', 'pool', 'surface',
   {'status': 'PASS', 'verified': 4, 'checks_run': 1}, True),
  ('25 Pool contract, check fails', 'check-fails', 'pool', 'surface',
   {'status': 'FAIL', 'reason': 'result_mismatch', 'interaction': 2, 'check': 1}, False),
  ('26 Pool contract, another message', 'empty-wrong', 'pool', 'surface',
   {'status': 'FAIL', 'reason': 'exception_mismatch', 'interaction': 4}, False),
  ('27 Pool contract, no exception', 'never-empty', 'pool', 'surface',
   {'status': 'FAIL', 'reason': 'missing_exception', 'interaction': 4}, False),
  ('28 surface, all written', 'written', 'client', 'surface',
   {'status': 'PASS', 'verified': 9}, True),
  ('29 implementation, all written', 'written', 'client', 'implementation',
   {'status': 'PASS', 'verified': 17, 'real_calls': 8, 'played_back': 0, 'confirmed': 1,
    'checks_run': 2}, True),
  ('30 implementation, Pool and Connection skeletons', 'pool-skeleton', 'client', 'implementation',
   {'status': 'PASS', 'verified': 17, 'real_calls': 0, 'played_back': 8, 'confirmed': 1,
    'checks_run': 0}, True),
  ('31 surface, Pool and Connection skeletons', 'pool-skeleton', 'client', 'surface',
   {'status': 'FAIL', 'reason': 'not_implemented', 'interaction': 3, 'actual.fn': 'Pool.take'},
   False),
  ('32 implementation, attach shares instead of copying', 'attach-wrong', 'client', 'implementation',
   {'status': 'FAIL', 'reason': 'copy_mismatch', 'interaction': 5, 'call': 1}, False),
  ('33 implementation, another message', 'empty-wrong', 'client', 'implementation',
   {'status': 'FAIL', 'reason': 'exception_mismatch', 'interaction': 8, 'call': 1}, False),
  ('34 implementation, no exception', 'never-empty', 'client', 'implementation',
   {'status': 'FAIL', 'reason': 'missing_exception', 'interaction': 8, 'call': 1}, False),
  ('35 implementation, a move in Python', 'written', 'client-move', 'implementation',
   {'status': 'ERROR', 'reason': 'invalid_recording'}, False),
  ('36 Pool contract, Connection skeleton', 'connection-skeleton', 'pool', 'surface',
   {'status': 'FAIL', 'reason': 'not_implemented', 'interaction': 3, 'actual.fn': 'Connection.send',
    'checks_skipped': 1}, False),
  ('37 surface, Client.connect a skeleton', 'connect-skeleton', 'client', 'surface',
   {'status': 'FAIL', 'reason': 'not_implemented', 'interaction': 3, 'actual.fn': 'Client.connect'},
   False),
]

CPP_STAGE2 = [
  ('24 Pool contract, written', 'written', 'pool', 'surface',
   {'status': 'PASS', 'verified': 4, 'checks_run': 1}, True),
  ('25 Pool contract, check fails', 'check-fails', 'pool', 'surface',
   {'status': 'FAIL', 'reason': 'result_mismatch', 'interaction': 2, 'check': 1}, False),
  ('26 Pool contract, another message', 'empty-wrong', 'pool', 'surface',
   {'status': 'FAIL', 'reason': 'exception_mismatch', 'interaction': 4}, False),
  ('27 Pool contract, no exception', 'never-empty', 'pool', 'surface',
   {'status': 'FAIL', 'reason': 'missing_exception', 'interaction': 4}, False),
  ('28 surface, all written', 'written', 'client', 'surface',
   {'status': 'PASS', 'verified': 10}, True),
  ('29 implementation, all written', 'written', 'client', 'implementation',
   {'status': 'PASS', 'verified': 24, 'real_calls': 14, 'played_back': 0, 'confirmed': 3,
    'checks_run': 3}, True),
  ('30 implementation, Pool and Connection skeletons', 'pool-skeleton', 'client', 'implementation',
   {'status': 'PASS', 'verified': 24, 'real_calls': 5, 'played_back': 9, 'confirmed': 3,
    'checks_run': 0}, True),
  ('31 surface, Pool and Connection skeletons', 'pool-skeleton', 'client', 'surface',
   {'status': 'FAIL', 'reason': 'not_implemented', 'interaction': 3, 'actual.fn': 'Pool::take()'},
   False),
  ('32 implementation, attach moves instead of copying', 'attach-wrong', 'client', 'implementation',
   {'status': 'FAIL', 'reason': 'copy_mismatch', 'interaction': 5, 'call': 1}, False),
  ('33 implementation, another message', 'empty-wrong', 'client', 'implementation',
   {'status': 'FAIL', 'reason': 'exception_mismatch', 'interaction': 8, 'call': 1}, False),
  ('34 implementation, no exception', 'never-empty', 'client', 'implementation',
   {'status': 'FAIL', 'reason': 'missing_exception', 'interaction': 8, 'call': 1}, False),
  ('35 implementation, set where the code moves', 'written', 'client-set', 'implementation',
   {'status': 'FAIL', 'reason': 'member_mismatch', 'interaction': 3}, False),
  ('36 Pool contract, Connection skeleton', 'connection-skeleton', 'pool', 'surface',
   {'status': 'FAIL', 'reason': 'not_implemented', 'interaction': 3,
    'actual.fn': 'Connection::send(const std::string&)', 'checks_skipped': 1}, False),
  ('37 surface, Client::connect a skeleton', 'connect-skeleton', 'client', 'surface',
   {'status': 'FAIL', 'reason': 'not_implemented', 'interaction': 3, 'actual.fn': 'Client::connect()'},
   False),
]

# Stage 3a: objects returned by value bound in place, out parameters, the
# Values forms, an exception played back by type, and `type` on a real result.
CPP_STAGE3A = [
  ('38 Keeper surface', 'written', 'keeper', 'surface', {'status': 'PASS', 'verified': 8}, True),
  ('39 Keeper implementation, all written', 'written', 'keeper', 'implementation',
   {'status': 'PASS', 'verified': 18, 'real_calls': 10, 'played_back': 0, 'checks_run': 1}, True),
  ('40 Keeper implementation, Pool and Connection skeletons', 'pool-skeleton', 'keeper', 'implementation',
   {'status': 'PASS', 'verified': 18, 'real_calls': 2, 'played_back': 8}, True),
  ('41 Keeper assigns its member instead of initialising it', 'keeper-assigns', 'keeper', 'implementation',
   {'status': 'FAIL', 'reason': 'member_mismatch', 'interaction': 2}, False),
  # MSVC returns even a small class from a member function through a hidden
  # pointer, so `t` is bound by address and the wrong receiver is caught; the
  # Itanium ABIs, MinGW's too, return the Ticket in registers, so `t` is bound
  # at its first use and the wrong Ticket shows in the result.
  ('42 Keeper asks another Ticket for its number', 'number-wrong', 'keeper', 'implementation',
   {'status': 'FAIL', 'reason': 'receiver_mismatch' if MSVC else 'result_mismatch',
    'interaction': 5, 'call': 'result'}, False),
  ('43 Keeper, the Pool fills in the wrong name', 'fill-wrong', 'keeper', 'implementation',
   {'status': 'FAIL', 'reason': 'out_mismatch', 'interaction': 7, 'call': 1}, False),
  ('44 Pool out parameters', 'written', 'pool-out', 'surface', {'status': 'PASS', 'verified': 4}, False),
  ('45 Pool out parameters, the wrong name', 'fill-wrong', 'pool-out', 'surface',
   {'status': 'FAIL', 'reason': 'out_mismatch', 'interaction': 3}, False),
  ('46 Meter contract', 'written', 'meter', 'surface', {'status': 'PASS', 'verified': 8}, False),
  ('47 Gauge surface', 'written', 'gauge', 'surface', {'status': 'PASS', 'verified': 9}, False),
  ('48 Gauge implementation, all written', 'written', 'gauge', 'implementation',
   {'status': 'PASS', 'real_calls': 5, 'played_back': 0}, False),
  ('49 Gauge implementation, Meter skeleton', 'meter-skeleton', 'gauge', 'implementation',
   {'status': 'PASS', 'real_calls': 0, 'played_back': 5}, False),
  ('50 Meter contract, ratio outside epsilon', 'meter-wrong', 'meter', 'surface',
   {'status': 'FAIL', 'reason': 'result_mismatch', 'interaction': 4}, False),
]

# Stage 3b: arguments copied or moved, pointer and smart-pointer results and
# null, a noexcept function not written yet, and a signal crossing a hook.
CPP_STAGE3B = [
  ('52 Borrower surface', 'written', 'borrower', 'surface', {'status': 'PASS', 'verified': 13}, True),
  ('53 Borrower implementation, all written', 'written', 'borrower', 'implementation',
   {'status': 'PASS', 'verified': 33, 'real_calls': 20, 'played_back': 0, 'confirmed': 2}, True),
  ('54 Borrower implementation, Depot a skeleton', 'depot-skeleton', 'borrower', 'implementation',
   {'status': 'PASS', 'verified': 33, 'real_calls': 13, 'played_back': 7, 'confirmed': 2}, True),
  ('55 Borrower implementation, open and port not written', 'open-skeleton', 'borrower', 'implementation',
   {'status': 'PASS', 'verified': 33, 'real_calls': 17, 'played_back': 3, 'confirmed': 2}, True),
  ('56 Borrower surface, port not written (noexcept)', 'open-skeleton', 'borrower', 'surface',
   {'status': 'FAIL', 'reason': 'not_implemented', 'interaction': 8, 'actual.fn': 'Connection::port() const'},
   False),
  ('57 Borrower lends by moving', 'lend-moves', 'borrower', 'implementation',
   {'status': 'FAIL', 'reason': 'copy_mismatch', 'interaction': 3, 'call': 1}, False),
  ('58 Depot contract', 'written', 'depot', 'surface', {'status': 'PASS', 'verified': 11, 'checks_run': 2}, False),
  ('59 Depot contract, find never null', 'find-wrong', 'depot', 'surface',
   {'status': 'FAIL', 'reason': 'result_mismatch', 'interaction': 11}, False),
  ('60 Borrower constructs a local where the recording has new', 'new-plain', 'borrower', 'implementation',
   {'status': 'FAIL', 'reason': 'call_mismatch', 'interaction': 12, 'call': 1}, False),
]

PY_STAGE3A = [
  ('38 Keeper surface', 'written', 'keeper', 'surface', {'status': 'PASS', 'verified': 6}, True),
  ('39 Keeper implementation, all written', 'written', 'keeper', 'implementation',
   {'status': 'PASS', 'verified': 12, 'real_calls': 6, 'played_back': 0}, True),
  ('40 Keeper implementation, Pool and Connection skeletons', 'pool-skeleton', 'keeper', 'implementation',
   {'status': 'PASS', 'verified': 12, 'real_calls': 0, 'played_back': 6}, True),
  ('41 Keeper keeps a copy instead of what the Pool returned', 'keeper-assigns', 'keeper', 'implementation',
   {'status': 'FAIL', 'reason': 'member_mismatch', 'interaction': 2}, False),
  ('43 Keeper, the Pool fills in the wrong name', 'fill-wrong', 'keeper', 'implementation',
   {'status': 'FAIL', 'reason': 'out_mismatch', 'interaction': 5, 'call': 1}, False),
  ('44 Pool out parameters', 'written', 'pool-out', 'surface', {'status': 'PASS', 'verified': 3}, False),
  ('45 Pool out parameters, the wrong name', 'fill-wrong', 'pool-out', 'surface',
   {'status': 'FAIL', 'reason': 'out_mismatch', 'interaction': 2}, False),
  ('46 Meter contract', 'written', 'meter', 'surface', {'status': 'PASS', 'verified': 10}, False),
  ('47 Gauge surface', 'written', 'gauge', 'surface', {'status': 'PASS', 'verified': 12}, False),
  ('48 Gauge implementation, all written', 'written', 'gauge', 'implementation',
   {'status': 'PASS', 'real_calls': 8, 'played_back': 0}, False),
  ('49 Gauge implementation, Meter skeleton', 'meter-skeleton', 'gauge', 'implementation',
   {'status': 'PASS', 'real_calls': 0, 'played_back': 8}, False),
  ('50 Meter contract, a list where the type says tuple', 'meter-wrong', 'meter', 'surface',
   {'status': 'FAIL', 'reason': 'result_mismatch', 'interaction': 2}, False),
  ('51 Pool contract, a subclass where the type says Connection', 'take-subclass', 'pool', 'surface',
   {'status': 'FAIL', 'reason': 'result_mismatch', 'interaction': 2}, False),
]

PY_STAGE3B = [
  ('52 Borrower surface', 'written', 'borrower', 'surface', {'status': 'PASS', 'verified': 8}, True),
  ('53 Borrower implementation, all written', 'written', 'borrower', 'implementation',
   {'status': 'PASS', 'verified': 16, 'real_calls': 8, 'played_back': 0, 'confirmed': 1}, True),
  ('54 Borrower implementation, Depot a skeleton', 'depot-skeleton', 'borrower', 'implementation',
   {'status': 'PASS', 'verified': 16, 'real_calls': 2, 'played_back': 6}, True),
  ('55 Borrower implementation, open not written', 'open-skeleton', 'borrower', 'implementation',
   {'status': 'PASS', 'verified': 16, 'real_calls': 6, 'played_back': 2}, True),
  ('56 Borrower surface, open not written', 'open-skeleton', 'borrower', 'surface',
   {'status': 'FAIL', 'reason': 'not_implemented', 'interaction': 6, 'actual.fn': 'Connection.open'}, False),
  ('57 Borrower lends its own Connection', 'lend-shares', 'borrower', 'implementation',
   {'status': 'FAIL', 'reason': 'copy_mismatch', 'interaction': 3, 'call': 1}, False),
  ('58 Depot contract', 'written', 'depot', 'surface', {'status': 'PASS', 'verified': 8}, False),
  ('59 Depot contract, find never None', 'find-wrong', 'depot', 'surface',
   {'status': 'FAIL', 'reason': 'result_mismatch', 'interaction': 8}, False),
]

# Stage 3c: values made as the program would make them, named through the
# recording's imports: a type of the code's own, `type` with `value` or
# `pargs`, an exception of any type, `note`, `symbol` and `compare`
# (operators, lists, in/out parameters, the self-check, a comparator); and,
# since stage 3d, names inside values, a long double's own digits, the
# self-check at playback, an in/out's way in by a compare of its own, and a
# name bound with an exact expected standing for the recorded value.
CPP_STAGE3C = [
  ('61 Kinds contract', 'written', 'kinds', 'surface', {'status': 'PASS', 'verified': 41}, True),
  ('62 Kinds contract, tag returns another string', 'tag-wrong', 'kinds', 'surface',
   {'status': 'FAIL', 'reason': 'result_mismatch', 'interaction': 9, 'actual.result.type': 'rt::string_view'},
   False),
  ('63 Kinds contract, counts gives every word 1', 'counts-wrong', 'kinds', 'surface',
   {'status': 'FAIL', 'reason': 'result_mismatch', 'interaction': 15, 'actual.result.a': 1}, False),
  ('64 Recorder surface', 'written', 'recorder', 'surface', {'status': 'PASS', 'verified': 28}, True),
  ('65 Recorder implementation, all written', 'written', 'recorder', 'implementation',
   {'status': 'PASS', 'verified': 54, 'real_calls': 26, 'played_back': 0}, True),
  ('66 Recorder implementation, Kinds a skeleton', 'kinds-skeleton', 'recorder', 'implementation',
   {'status': 'PASS', 'verified': 54, 'real_calls': 0, 'played_back': 26}, True),
  ('67 Recorder surface, Kinds a skeleton', 'kinds-skeleton', 'recorder', 'surface',
   {'status': 'FAIL', 'reason': 'not_implemented', 'interaction': 3, 'actual.fn': Prefix('Kinds::sum(')}, False),
  ('68 Recorder implementation, tag passes another string', 'args-wrong', 'recorder', 'implementation',
   {'status': 'FAIL', 'reason': 'argument_mismatch', 'interaction': 10, 'call': 'result'}, False),
  ('69 an explicit constructor written as a plain value', 'written', 'kinds-explicit', 'surface',
   {'status': 'ERROR', 'reason': 'map_build_failed'}, False),
  ('70 a value with no operator== checked', 'written', 'kinds-opaque', 'surface',
   {'status': 'ERROR', 'reason': 'map_build_failed'}, False),
  ('71 an import that isn\'t an include', 'written', 'kinds-bad-import', 'surface',
   {'status': 'ERROR', 'reason': 'invalid_recording'}, False),
  ('72 an import that doesn\'t compile', 'written', 'kinds-missing-import', 'surface',
   {'status': 'INCOMPLETE', 'reason': 'import_build_failed'}, False),
  ('73 a bare string where a char goes', 'written', 'kinds-bad-char', 'surface',
   {'status': 'ERROR', 'reason': 'invalid_recording', 'message': Prefix('"a" where a char goes')}, False),
  ('74 a C string compared by strcmp with another', 'written', 'kinds-compare-wrong', 'surface',
   {'status': 'FAIL', 'reason': 'result_mismatch', 'interaction': 2}, False),
  ('75 a symbol that is an expression, not a name', 'written', 'kinds-bad-symbol', 'surface',
   {'status': 'ERROR', 'reason': 'invalid_recording'}, False),
  ('76 a value outside a range: the second call of the list fails', 'written', 'kinds-range-wrong', 'surface',
   {'status': 'FAIL', 'reason': 'result_mismatch', 'interaction': 2, 'compare': 2}, False),
  ('77 a value that fails its own compare, played back', 'kinds-skeleton', 'kinds-self-conflict', 'implementation',
   {'status': 'ERROR', 'reason': 'invalid_recording'}, 'no-teardown'),
  ('77 a value that fails its own compare, called for real', 'written', 'kinds-self-conflict', 'implementation',
   {'status': 'PASS', 'played_back': 0}, False),
  ('78 a comparator of the code\'s own', 'written', 'kinds-comparator', 'surface', {'status': 'PASS'}, False),
  ('79 a comparator not written yet', 'comparator-skeleton', 'kinds-comparator', 'surface',
   {'status': 'FAIL', 'reason': 'not_implemented', 'interaction': 2, 'actual.fn': Prefix('within_limit')}, False),
  ('98 an in/out parameter whose way in fails its own compare', 'inout-wrong', 'recorder', 'implementation',
   {'status': 'FAIL', 'reason': 'argument_mismatch', 'interaction': 28, 'call': 1}, False),
]

PY_STAGE3C = [
  ('61 Kinds contract, names through an import of the module', 'written', 'kinds', 'surface',
   {'status': 'PASS', 'verified': 20}, True),
  ('62 Kinds contract, tag changes the text', 'tag-wrong', 'kinds', 'surface',
   {'status': 'FAIL', 'reason': 'result_mismatch', 'interaction': 2}, False),
  ('64 Recorder surface', 'written', 'recorder', 'surface', {'status': 'PASS', 'verified': 13}, True),
  ('65 Recorder implementation, all written', 'written', 'recorder', 'implementation',
   {'status': 'PASS', 'verified': 24, 'real_calls': 11, 'played_back': 0}, True),
  ('66 Recorder implementation, Kinds a skeleton', 'kinds-skeleton', 'recorder', 'implementation',
   {'status': 'PASS', 'verified': 24, 'real_calls': 0, 'played_back': 11}, True),
  ('67 Recorder surface, Kinds a skeleton', 'kinds-skeleton', 'recorder', 'surface',
   {'status': 'FAIL', 'reason': 'not_implemented', 'interaction': 3, 'actual.fn': 'Kinds.tag'}, False),
  ('68 Recorder implementation, tag passes another Name', 'args-wrong', 'recorder', 'implementation',
   {'status': 'FAIL', 'reason': 'argument_mismatch', 'interaction': 3, 'call': 'result'}, False),
  ('71 an import that isn\'t an import statement', 'written', 'kinds-bad-import', 'surface',
   {'status': 'ERROR', 'reason': 'invalid_recording'}, False),
  ('72 an import of a module that doesn\'t exist', 'written', 'kinds-missing-import', 'surface',
   {'status': 'ERROR', 'reason': 'import_failed'}, False),
  ('74 a number compared by math.isclose with another', 'written', 'kinds-compare-wrong', 'surface',
   {'status': 'FAIL', 'reason': 'result_mismatch', 'interaction': 2}, False),
  ('75 a symbol that is an expression, not a name', 'written', 'kinds-bad-symbol', 'surface',
   {'status': 'ERROR', 'reason': 'invalid_recording'}, False),
  ('76 a value outside a range: the second call of the list fails', 'written', 'kinds-range-wrong', 'surface',
   {'status': 'FAIL', 'reason': 'result_mismatch', 'interaction': 2, 'compare': 2}, False),
  ('77 a value that fails its own compare, played back', 'kinds-skeleton', 'kinds-self-conflict', 'implementation',
   {'status': 'ERROR', 'reason': 'invalid_recording'}, False),
  ('77 a value that fails its own compare, called for real', 'written', 'kinds-self-conflict', 'implementation',
   {'status': 'PASS', 'played_back': 0}, False),
  ('78 a comparator of the code\'s own', 'written', 'kinds-comparator', 'surface', {'status': 'PASS'}, False),
  ('79 a comparator not written yet', 'comparator-skeleton', 'kinds-comparator', 'surface',
   {'status': 'FAIL', 'reason': 'not_implemented', 'interaction': 2, 'actual.fn': 'within_limit'}, False),
  ('98 an in/out parameter whose way in fails its own compare', 'inout-wrong', 'recorder', 'implementation',
   {'status': 'FAIL', 'reason': 'argument_mismatch', 'interaction': 13, 'call': 1}, False),
]

# Stage 3d-1a: a Plan on a Geo. C++: a Vec3 that arm64 returns in registers,
# bound at first use; by-value arguments passed on as they came, counted by
# their copies and destructions (with MSVC, a Token comes in a register, a
# Lease by address); both languages: an abstract result played back as the
# class `type` names.
CPP_STAGE3D = [
  ('80 Geo contract', 'written', 'geo', 'surface', {'status': 'PASS', 'verified': 9}, True),
  ('81 Plan surface', 'written', 'plan', 'surface', {'status': 'PASS', 'verified': 8}, True),
  ('82 Plan implementation, all written', 'written', 'plan', 'implementation',
   {'status': 'PASS', 'verified': 17, 'real_calls': 9, 'played_back': 0}, True),
  ('83 Plan implementation, Geo a skeleton', 'geo-skeleton', 'plan', 'implementation',
   {'status': 'PASS', 'verified': 17, 'real_calls': 1, 'played_back': 8}, True),
  ('84 Plan surface, Geo a skeleton', 'geo-skeleton', 'plan', 'surface',
   {'status': 'FAIL', 'reason': 'not_implemented', 'interaction': 3, 'actual.fn': Prefix('Geo::origin(')}, False),
  ('85 an abstract played-back result with no type', 'geo-skeleton', 'plan-abstract-untyped', 'implementation',
   {'status': 'ERROR', 'reason': 'invalid_recording'}, False),
]

PY_STAGE3D = [
  ('80 Geo contract', 'written', 'geo', 'surface', {'status': 'PASS', 'verified': 3}, True),
  ('81 Plan surface', 'written', 'plan', 'surface', {'status': 'PASS', 'verified': 4}, True),
  ('82 Plan implementation, all written', 'written', 'plan', 'implementation',
   {'status': 'PASS', 'verified': 7, 'real_calls': 3, 'played_back': 0}, True),
  ('83 Plan implementation, Geo a skeleton', 'geo-skeleton', 'plan', 'implementation',
   {'status': 'PASS', 'verified': 7, 'real_calls': 1, 'played_back': 2}, True),
  ('84 Plan surface, Geo a skeleton', 'geo-skeleton', 'plan', 'surface',
   {'status': 'FAIL', 'reason': 'not_implemented', 'interaction': 3, 'actual.fn': 'Geo.make'}, False),
  ('85 an abstract played-back result with no type', 'geo-skeleton', 'plan-abstract-untyped', 'implementation',
   {'status': 'ERROR', 'reason': 'invalid_recording'}, False),
]

# Stage 3d-1b: free functions at the top level and in calls, and callables
# the API under test calls back: a function passed as a value, and an object
# with a call operator, named; while they're skeletons, their calls are
# played back from the recording. A callable built by Replay from a type.
CALLBACK_CASES = [
  ('86 Chooser surface', 'written', 'chooser', 'surface', {'status': 'PASS', 'verified': 5}, True),
  ('87 Chooser implementation, all written', 'written', 'chooser', 'implementation',
   {'status': 'PASS', 'verified': 11, 'real_calls': 6, 'played_back': 0}, True),
  ('88 Chooser implementation, the callbacks skeletons', 'callbacks-skeleton', 'chooser', 'implementation',
   {'status': 'PASS', 'verified': 11, 'real_calls': 0, 'played_back': 6}, True),
  ('90 a callable built from its type, surface', 'written', 'chooser-value', 'surface',
   {'status': 'PASS', 'verified': 3}, True),
  ('90 a callable built from its type, implementation', 'written', 'chooser-value', 'implementation',
   {'status': 'PASS', 'verified': 3}, True),
  ('91 a function value naming no such function', 'written', 'chooser-bad-function', 'surface',
   {'status': 'ERROR', 'reason': 'invalid_recording'}, False),
]
# Stage 3d-2 (C++): every kind of `new` (plain, nothrow, a class's own,
# aligned, and new[] with a record per element) told from a plain
# construction, and a std::unique_ptr with a deleter of its own, played back
# from the function `from` names. Stage 3e adds the rest of new[] (with a
# count before the elements, by the default constructor, a class's own and
# an aligned one) and a std::unique_ptr whose deleter is a function.
SHOP_CASES = [
  ('92 Shop surface', 'written', 'shop', 'surface', {'status': 'PASS', 'verified': 14}, True),
  ('93 Shop implementation, all written', 'written', 'shop', 'implementation',
   {'status': 'PASS', 'verified': 42, 'real_calls': 28, 'played_back': 0}, True),
  ('94 Shop implementation, its dependencies skeletons', 'shop-deps-skeleton', 'shop', 'implementation',
   {'status': 'PASS', 'verified': 42, 'real_calls': 15, 'played_back': 13}, True),
  ('95 Shop surface, its dependencies skeletons', 'shop-deps-skeleton', 'shop', 'surface',
   {'status': 'FAIL', 'reason': 'not_implemented', 'interaction': 3, 'actual.fn': Prefix('Part::value(')}, False),
  ('96 a new[] recorded as two new', 'written', 'shop-wrong-new', 'implementation',
   {'status': 'FAIL', 'reason': 'call_mismatch', 'interaction': 3, 'call': 1}, False),
  ('97 a deleter of its own, played back with no from', 'shop-deps-skeleton', 'shop-no-from', 'implementation',
   {'status': 'ERROR', 'reason': 'invalid_recording'}, False),
]

CPP_STAGE3D += CALLBACK_CASES[:3] + [
  ('89 Chooser surface, the callbacks skeletons', 'callbacks-skeleton', 'chooser', 'surface',
   {'status': 'FAIL', 'reason': 'not_implemented', 'interaction': 3, 'actual.fn': Prefix('less(')}, False),
] + CALLBACK_CASES[3:] + SHOP_CASES
PY_STAGE3D += CALLBACK_CASES[:3] + [
  ('89 Chooser surface, the callbacks skeletons', 'callbacks-skeleton', 'chooser', 'surface',
   {'status': 'FAIL', 'reason': 'not_implemented', 'interaction': 3, 'actual.fn': 'less'}, False),
] + CALLBACK_CASES[3:]

# Stage 3e, in both languages: no teardown after an ERROR found mid-run;
# Replay's own top-level calls to functions other records name in calls; a
# virtual function named by the override that runs; a check that changes what
# the code sees, found by running without checks; and a callable passed as a
# copy, whose calls are listed under the original's name. C++ adds operators
# and templates in identifiers (the Shelf on Slots), and characters written
# only with their type; both add a record's own checks. The rest of new[] and
# a function-pointer deleter are in the Shop's cases above.
STAGE3E = [
  ('99 a name used before it is bound: an ERROR mid-run, no teardown', 'written', 'stack-unbound', 'surface',
   {'status': 'ERROR', 'reason': 'invalid_recording'}, 'no-teardown'),
  ('100 Replay calls functions other records name in calls', 'written', 'stack-direct', 'implementation',
   {'status': 'PASS', 'verified': 9, 'real_calls': 3, 'played_back': 0}, True),
  ('101 a virtual function named by the override that runs', 'written', 'plan-virtual', 'implementation',
   {'status': 'PASS', 'verified': 6, 'real_calls': 3, 'played_back': 0}, True),
  ('102 the override a skeleton: played back', 'sides-skeleton', 'plan-virtual', 'implementation',
   {'status': 'PASS', 'verified': 6, 'real_calls': 2, 'played_back': 1}, True),
  ('108 a check that changes what the code sees: the runs with and without checks differ', 'check-changes', 'pool',
   'surface', {'status': 'FAIL', 'reason': 'check_side_effect', 'interaction': 3, 'with_checks.reason': 'result_mismatch',
               'without_checks.status': 'PASS'}, False),
  ('109 a callable passed as a copy, its calls listed under the original', 'written', 'chooser-copy', 'implementation',
   {'status': 'PASS', 'verified': 5, 'real_calls': 2, 'played_back': 0}, True),
  ('110 the copied callable a skeleton: its calls played back', 'callbacks-skeleton', 'chooser-copy', 'implementation',
   {'status': 'PASS', 'verified': 5, 'real_calls': 0, 'played_back': 2}, True),
]
CPP_STAGE3E = STAGE3E + [
  ('103 the override a skeleton, at the surface', 'sides-skeleton', 'plan-virtual', 'surface',
   {'status': 'FAIL', 'reason': 'not_implemented', 'interaction': 3, 'actual.fn': Prefix('Square::sides(')}, False),
  ('104 Shelf surface: operators and templates', 'written', 'shelf', 'surface', {'status': 'PASS', 'verified': 8}, True),
  ('105 Shelf implementation, all written', 'written', 'shelf', 'implementation',
   {'status': 'PASS', 'verified': 17, 'real_calls': 9, 'played_back': 0}, True),
  ('106 Shelf implementation, Slots\' operators and the templates not written', 'slots-skeleton', 'shelf',
   'implementation', {'status': 'PASS', 'verified': 17, 'real_calls': 2, 'played_back': 7}, True),
  ('107 Shelf surface, Slots\' operators not written', 'slots-skeleton', 'shelf', 'surface',
   {'status': 'FAIL', 'reason': 'not_implemented', 'interaction': 2, 'actual.fn': Prefix('Slots::operator[](int)')},
   False),
  ('111 a record\'s own checks, surface', 'written', 'shelf-check', 'surface',
   {'status': 'PASS', 'verified': 3, 'checks_run': 4}, True),
  ('112 a record\'s own checks, implementation: peek\'s calls into Slots not listed', 'written', 'shelf-check',
   'implementation', {'status': 'PASS', 'verified': 6, 'real_calls': 3, 'played_back': 0, 'checks_run': 4}, True),
  ('113 a record\'s own check through a skeleton: skipped', 'slots-skeleton', 'shelf-check', 'implementation',
   {'status': 'PASS', 'verified': 6, 'real_calls': 1, 'played_back': 2, 'checks_run': 3, 'checks_skipped': 1}, True),
  # A character is written with its type, {"type": "char", "value": "a"}.
  ('114 a bare number where a char goes, in a result', 'written', 'kinds-bare-number', 'surface',
   {'status': 'ERROR', 'reason': 'invalid_recording', 'message': Prefix('98 where a char goes')}, False),
  ('115 two characters in a char', 'written', 'kinds-two-chars', 'surface',
   {'status': 'ERROR', 'reason': 'invalid_recording', 'message': Prefix('a char holds one character')}, False),
  ('116 a character a char can\'t hold', 'written', 'kinds-wide-in-char', 'surface',
   {'status': 'ERROR', 'reason': 'invalid_recording', 'message': Prefix('"é" doesn\'t fit in a char')}, False),
  ('117 a char result reported as a recording writes it', 'written', 'kinds-char-wrong', 'surface',
   {'status': 'FAIL', 'reason': 'result_mismatch', 'interaction': 2, 'actual.result.type': 'char',
    'actual.result.value': 'b'}, False),
  # A set on what a free function returns by value: with MSVC a small plain
  # aggregate comes back in registers, so it is bound at its first use.
  ('118 free functions\' by-value results, all written', 'written', 'maker', 'implementation',
   {'status': 'PASS', 'verified': 7, 'real_calls': 4, 'played_back': 0}, True),
  ('119 free functions\' by-value results played back', 'maker-skeleton', 'maker', 'implementation',
   {'status': 'PASS', 'verified': 7, 'real_calls': 2, 'played_back': 2}, True),
  ('120 a free function\'s result through memory: another object asked', 'maker-other', 'maker', 'implementation',
   {'status': 'FAIL', 'reason': 'receiver_mismatch', 'interaction': 3, 'call': 2}, False),
]
PY_STAGE3E = STAGE3E + [
  ('103 the override a skeleton, at the surface', 'sides-skeleton', 'plan-virtual', 'surface',
   {'status': 'FAIL', 'reason': 'not_implemented', 'interaction': 3, 'actual.fn': 'Square.sides'}, False),
  ('111 a record\'s own checks, surface', 'written', 'stack-check', 'surface',
   {'status': 'PASS', 'verified': 3, 'checks_run': 4}, True),
  ('112 a record\'s own checks, implementation: peek\'s calls into the Array not listed', 'written', 'stack-check',
   'implementation', {'status': 'PASS', 'verified': 6, 'real_calls': 3, 'played_back': 0, 'checks_run': 4}, True),
  ('113 a record\'s own check through a skeleton: skipped', 'array-skeleton', 'stack-check', 'implementation',
   {'status': 'PASS', 'verified': 6, 'real_calls': 1, 'played_back': 2, 'checks_run': 3, 'checks_skipped': 1}, True),
]

# Stage 3f (C++): the calibration. Every C++ case runs on the facts it
# measured for the toolchain; these change what it finds. A seventh field
# holds the case's own environment.
CPP_STAGE3F = [
  # Without -fno-ipa-stack-alignment, GCC on x86-64 Linux calls
  # Slots::operator[](int) from Shelf::push misaligned; calibration finds it,
  # and the hooks realign. MinGW's GCC 15.2 keeps the alignment even so.
  ('122 GCC\'s stack alignment left reduced: the hooks realign', 'written', 'shelf-check', 'implementation',
   {'status': 'PASS', 'verified': 6, 'real_calls': 3, 'checks_run': 4,
    'calibration.realign_hooks': GCC and sys.platform.startswith('linux') and not ARM64}, True,
   {'REPLAY_PROOF_KEEP_IPA_STACK_ALIGNMENT': '1'}),
  # Only longjmp to try: MSVC's unwinds, running a destructor of a frame it
  # leaves, so nothing is left to come back with.
  ('123 the signal\'s way back only longjmp', 'written', 'stack', 'implementation',
   {'status': 'ERROR', 'reason': 'platform_check_failed',
    'message': Prefix('platform_check_failed: on this toolchain')} if MSVC else
   {'status': 'PASS', 'calibration.jump': 'longjmp'}, False, {'REPLAY_CALIBRATION_JUMPS': 'longjmp'}),
  # A wrong fact, put in by hand: a member function's result pointer taken to
  # come where `this` does, for a 24-byte class with a copy constructor of its
  # own. Replay's self-check binds its Ticket to the wrong object and fails.
  ('124 a wrong fact: the self-check fails', 'written', 'stack', 'implementation',
   {'status': 'ERROR', 'reason': 'platform_check_failed',
    'message': Contains('self-check of a member function\'s result by value')}, False,
   {'REPLAY_CALIBRATION_FAKE': 'result member 24 23=' + ('rcx' if MSVC and not ARM64 else 'x0' if ARM64 else
                                                        'rdx' if MINGW else 'rsi')}),
]

CASES = {'python': PY_CASES + FAILURE_CASES + PY_STAGE2 + PY_STAGE3A + PY_STAGE3B + PY_STAGE3C + PY_STAGE3D
                   + PY_STAGE3E,
         'cpp': CPP_CASES + FAILURE_CASES + CPP_STAGE2 + CPP_STAGE3A + CPP_STAGE3B + CPP_STAGE3C + CPP_STAGE3D
                + CPP_STAGE3E + CPP_STAGE3F}


def expected_facts():
  """What calibration measures on this toolchain, as REPLAY.md documents it: case 121's expectations.

  Results and arguments for a class with a user-provided copy constructor
  (key 24) and one with a user-provided destructor only (key 21).
  """
  if MSVC:
    member, free = ('x1', 'x0') if ARM64 else ('rdx', 'rcx')
  elif MINGW:
    member = free = 'rcx'
  else:
    member = free = 'x8' if ARM64 else 'rdi'
  return {
      'jump': 'restore' if os.name == 'nt' else 'longjmp',
      'calls_aligned': True,
      'callee_destroys': MSVC,
      'result member 24 23': member,  # a 24-byte class with a user copy constructor, from a member function
      'result free 24 23': free,      # ... from a free one
      'by_address 24 7': 1,           # an 8-byte one, by value: by address everywhere
      'by_address 21 7': 0 if MSVC else 1,  # an 8-byte one with a user destructor: MSVC passes it in a register
      'by_address 21 23': 1,
  }


def calibration_facts():
  """Case 121: the facts calibration measured for the implementation view, against expected_facts()."""
  probe = run_case('cpp', CPP_CASES[1])  # case 2: any implementation run reports its calibration
  fp = field(probe.get('result', {}), 'calibration.fingerprint')
  path = os.path.join(HERE, 'cpp', 'replay', '.calibration', f'{fp}.json')
  problems = [] if probe['ok'] else ['case 2 failed: ' + '; '.join(probe['problems'])]
  facts = {}
  if os.path.exists(path):
    with open(path, encoding='utf-8') as f:
      facts = json.load(f)['facts']
  else:
    problems.append(f'no facts kept for calibration {fp}')
  got = {}
  for name, want in expected_facts().items():
    value = facts.get(name.split()[0])
    if isinstance(value, dict):
      value = value.get(name.split(' ', 1)[1])
      if name.startswith('result ') and isinstance(value, int):
        regs = facts.get('registers', [])
        value = regs[value] if 0 <= value < len(regs) else {-1: 'no pointer', -2: 'unsettled'}.get(value, value)
    got[name] = value
    if value != want:
      problems.append(f'{name}: expected {want!r}, got {value!r}')
  return {'case': '121 calibration: the facts measured, as documented', 'ok': not problems, 'problems': problems,
          'facts': got, 'fingerprint': fp}


def field(result, path):
  value = result
  for part in path.split('.'):
    if isinstance(value, list) and part.isdigit() and int(part) < len(value):
      value = value[int(part)]
    elif isinstance(value, dict) and part in value:
      value = value[part]
    else:
      return '<absent>'
  return value


def working_copy(lang, state):
  """A fresh copy of the language's src/, with stages/<state>/ laid over it."""
  root = tempfile.mkdtemp(prefix=f'replay-{lang}-')
  shutil.copytree(os.path.join(HERE, lang, 'src'), root, dirs_exist_ok=True)
  if state != 'written':
    shutil.copytree(os.path.join(HERE, lang, 'stages', state), root, dirs_exist_ok=True)
  return root


def language_env(lang):
  env = dict(os.environ)
  if lang == 'python':
    env['PYTHONPATH'] = os.path.join(HERE, 'python')
    env['PYTHONDONTWRITEBYTECODE'] = '1'
  else:
    env['REPLAY_HOME'] = os.path.join(HERE, 'cpp', 'replay')
  return env


def run_case(lang, case):
  name, state, recording, view, expected, markers = case[:6]
  extra_env = case[6] if len(case) > 6 else {}
  root = working_copy(lang, state)
  try:
    result, log = controller.run_view(root, os.path.join(root, 'recordings', recording + '.jsonl'),
                                      view, dict(language_env(lang), **extra_env))
    problems = []
    for path, want in expected.items():
      got = field(result, path)
      if isinstance(want, Prefix) and isinstance(got, str):
        ok = got.startswith(want)
      elif isinstance(want, Contains) and isinstance(got, str):
        ok = want in got
      else:
        ok = got == want
      if not ok:
        problems.append(f'{path}: expected {want!r}, got {got!r}')
    if markers:
      teardown = markers is True and expected.get('status') == 'PASS'
      for marker, wanted in (('setup.marker', True), ('teardown.marker', teardown)):
        present = os.path.exists(os.path.join(root, marker))
        if present != wanted:
          problems.append(f'{marker} missing: init did not run' if wanted else
                          f'{marker} present: teardown ran after a FAIL or an ERROR')
    return {'case': name, 'state': state, 'recording': recording, 'view': view,
            'ok': not problems, 'problems': problems, 'result': result, 'log': log}
  finally:
    shutil.rmtree(root, ignore_errors=True)


def production(lang):
  """The code under test with nothing from Replay: case 14."""
  root = working_copy(lang, 'written')
  try:
    if lang == 'python':
      env = dict(os.environ, PYTHONDONTWRITEBYTECODE='1')
      env.pop('PYTHONPATH', None)
      proc = subprocess.run([sys.executable, 'production_check.py'], cwd=root, env=env,
                            capture_output=True, text=True, check=False)
    else:
      env = language_env(lang)
      proc = subprocess.run([sys.executable, 'production_check.py'], cwd=root, env=env,
                            capture_output=True, text=True, check=False)
    out = (proc.stdout + proc.stderr).strip()
    return {'case': '14 production, all written', 'ok': proc.returncode == 0,
            'problems': [] if proc.returncode == 0 else [out[-1500:]], 'output': out[-1500:]}
  finally:
    shutil.rmtree(root, ignore_errors=True)


def run_all(lang, cases, jobs):
  """Every case, `jobs` at a time; their results in the cases' order.

  The first case of each view runs alone, before the rest: the files the
  cases share under REPLAY_HOME (frida-gum's devkit, MinGW's fridashim.dll,
  the calibration of the view's toolchain) are made by the first case that
  needs them, and two cases making one at once would race. A case whose own
  environment changes the calibration (stage 3f's) makes a calibration only
  it uses.
  """
  results = [None] * len(cases)
  done = []

  def one(i):
    try:
      results[i] = run_case(lang, cases[i])
    except Exception as e:  # pylint: disable=broad-except
      # One case's own failure, reported as a mismatch, so that the others still run.
      results[i] = {'case': cases[i][0], 'ok': False, 'problems': [f'run_cases.py raised {e!r}'], 'result': {}}
    done.append(i)
    r = results[i]
    print(f'[{len(done)}/{len(cases)}] {"ok  " if r["ok"] else "BAD "} {r["case"]}', flush=True)

  first = {}
  for i, case in enumerate(cases):
    first.setdefault(case[3], i)
  for i in sorted(first.values()):
    one(i)
  rest = [i for i in range(len(cases)) if i not in first.values()]
  with concurrent.futures.ThreadPoolExecutor(max_workers=max(1, jobs)) as pool:
    for _ in pool.map(one, rest):  # each case's work is in its own processes
      pass
  return results


def main():
  """python run_cases.py <python|cpp> [--view surface|implementation] [--jobs <n>]: every case, or one view's."""
  lang = sys.argv[1]
  view = sys.argv[sys.argv.index('--view') + 1] if '--view' in sys.argv else None
  jobs = int(sys.argv[sys.argv.index('--jobs') + 1]) if '--jobs' in sys.argv else (os.cpu_count() or 1)
  results = run_all(lang, [case for case in CASES[lang] if view is None or case[3] == view], jobs)
  results.append(production(lang))
  if lang == 'cpp' and view in (None, 'implementation'):
    results.append(calibration_facts())
  failures = 0
  for r in results:
    status = r.get('result', {}).get('status', '')
    print(f'{"ok  " if r["ok"] else "BAD "} {r["case"]:<48} {status}')
    for p in r['problems']:
      print(f'       {p}')
    failures += not r['ok']
  name = f'results-{lang}-{platform.system().lower()}{"-" + view if view else ""}.json'
  with open(os.path.join(HERE, name), 'w', encoding='utf-8') as f:
    json.dump(results, f, indent=2)
  print(f'{len(results) - failures} of {len(results)} cases as expected; details in {name}')
  return 1 if failures else 0


if __name__ == '__main__':
  sys.exit(main())
