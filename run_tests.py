#!/usr/bin/env python3
"""run_tests.py: builds and runs every recording cases.json lists, and checks each outcome.

Usage, from anywhere:

  python run_tests.py [--langs cpp,python] [--jobs N] [--cxx COMPILER]
                      [--generator NAME] [--vcvars auto|none|PATH]
                      [--frida-devkit DIR] [--clean]

C++ is configured into build/cpp (the recordings' own commands name that
directory), built with `cmake --build`, and run with `ctest`; the cases whose
runner is "helper" are then built and run one at a time through their
recording's own build and run commands. Python cases run through Replay's
replay_run.py, or `python -m replay` alone. Every result is compared with the
case's expected status, reason, interaction and call, and with the
interaction count REPLAY.md's Result protocol defines. It prints a summary
and exits 1 if any outcome differs, 0 otherwise.

The compiler is CMake's choice, or --cxx, or CXX. On Windows, when neither is
given and cl isn't on PATH, the MSVC environment is loaded from the latest
Visual Studio (x64 or arm64, as the machine is). The generator must be a
single-config one (Ninja by default), since the recordings name
build/cpp/<name> as their test programs.
"""
import argparse
import dataclasses
import json
import os
import platform
import shutil
import subprocess
import sys
import time
import xml.etree.ElementTree as ElementTree
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parent
BUILD = ROOT / "build"
CPP_BUILD = BUILD / "cpp"
RESULTS = BUILD / "results"
LOGS = BUILD / "logs"
REPLAY = ROOT / "external" / "replay"
REPLAY_RUN = REPLAY / "cpp" / "tools" / "replay_run.py"
CTEST_RESULTS = CPP_BUILD / "replay" / "results"
EXIT_STATUS = {"PASS": 0, "FAIL": 1, "ERROR": 2, "INCOMPLETE": 3}


@dataclasses.dataclass
class Case:
  """One recording run: its code state, view and runner, and the outcome expected."""
  name: str
  lang: str
  runner: str
  recording: str
  view: str
  code: list
  expect: dict

  @property
  def recording_path(self):
    """The recording's absolute path."""
    return ROOT / self.recording


@dataclasses.dataclass
class Outcome:
  """What a run ended with: the result Replay wrote, or the controller's own finding."""
  result: dict
  source: str
  exit_code: object = None

  @property
  def status(self):
    """The result's status, or None without one."""
    return self.result.get("status")


def load_cases(path):
  """Read cases.json and return its cases as Case objects."""
  data = json.loads(path.read_text(encoding="utf-8"))
  return [Case(**case) for case in data["cases"]]


def read_recording(path):
  """Return a recording's configuration record and its call records."""
  lines = [line for line in path.read_text(encoding="utf-8").splitlines() if line.strip()]
  records = [json.loads(line) for line in lines]
  return records[0], records[1:]


def is_call(form):
  """Whether a result form is written as a call (REPLAY.md "Results")."""
  return isinstance(form, dict) and "fn" in form


def count_interactions(records, view):
  """Count a view's interactions as REPLAY.md's Result protocol defines them.

  In the surface view each top-level record is one; in the implementation
  view, so is each call in `calls` and each result written as a call. Check
  calls aren't counted.
  """
  count = len(records)
  if view == "implementation":
    for record in records:
      count += len(record.get("calls", []))
      count += 1 if is_call(record.get("result")) else 0
  return count


def has_checks(records):
  """Whether any record, or a result in one, has check calls."""
  def walk(value):
    """Search a JSON value for a `check` key."""
    if isinstance(value, dict):
      return "check" in value or any(walk(v) for v in value.values())
    if isinstance(value, list):
      return any(walk(v) for v in value)
    return False
  return any(walk(record) for record in records)


def read_result(path, source, exit_code=None):
  """Read a result file into an Outcome; a missing or malformed one is the controller's ERROR."""
  try:
    result = json.loads(path.read_text(encoding="utf-8"))
  except (OSError, ValueError) as error:
    result = {"status": "ERROR", "reason": "no_valid_result", "message": f"{path}: {error}"}
    return Outcome(result, "controller", exit_code)
  if not isinstance(result, dict) or result.get("status") not in EXIT_STATUS:
    result = {"status": "ERROR", "reason": "no_valid_result", "message": f"{path}: no status"}
    return Outcome(result, "controller", exit_code)
  return Outcome(result, source, exit_code)


def differences(case, outcome, records):
  """List how an outcome differs from the case's expected one; empty when it matches."""
  diffs = []
  result = outcome.result
  for key in ("status", "reason", "interaction", "call"):
    if key in case.expect and result.get(key) != case.expect[key]:
      diffs.append(f"{key}: expected {case.expect[key]!r}, got {result.get(key)!r}")
  if outcome.status == "PASS" and result.get("reason"):
    diffs.append(f"reason: a PASS with reason {result.get('reason')!r}")
  total = result.get("expected_interactions")
  if total is not None and total != count_interactions(records, case.view):
    diffs.append(f"expected_interactions: counted {count_interactions(records, case.view)}, got {total}")
  if outcome.status == "PASS" and result.get("verified") != total:
    diffs.append(f"verified: a PASS with {result.get('verified')} of {total} verified")
  return diffs


def run_logged(command, env, log, cwd=ROOT):
  """Run a command without a shell, its output appended to a log file; return its exit status."""
  log.parent.mkdir(parents=True, exist_ok=True)
  with log.open("a", encoding="utf-8", errors="replace") as out:
    out.write(f"$ {subprocess.list2cmdline([str(c) for c in command])}\n")
    out.flush()
    completed = subprocess.run([str(c) for c in command], cwd=cwd, env=env, stdout=out,
                               stderr=subprocess.STDOUT)
    out.write(f"[exit {completed.returncode}]\n")
  return completed.returncode


def python_on_path(env):
  """Make `python` in a recording's commands run this interpreter, on every system."""
  if os.name == "nt":
    directory = Path(sys.executable).parent
  else:
    directory = BUILD / "shim"
    directory.mkdir(parents=True, exist_ok=True)
    link = directory / "python"
    if not link.exists():
      link.symlink_to(sys.executable)
  env["PATH"] = str(directory) + os.pathsep + env.get("PATH", "")
  return env


def find_vcvars():
  """Find the latest Visual Studio's vcvars script for this machine, or None.

  An arm64 machine is told by Python's own architecture or, for an x64 Python
  emulated there, by the processor's name.
  """
  arm64 = (platform.machine().upper() in ("ARM64", "AARCH64")
           or "ARM" in os.environ.get("PROCESSOR_IDENTIFIER", "").upper())
  component = "ARM64" if arm64 else "x86.x64"
  vswhere = Path(os.environ.get("ProgramFiles(x86)", r"C:\Program Files (x86)"),
                 "Microsoft Visual Studio", "Installer", "vswhere.exe")
  if not vswhere.exists():
    return None
  found = subprocess.run([str(vswhere), "-latest", "-products", "*", "-requires",
                          f"Microsoft.VisualStudio.Component.VC.Tools.{component}",
                          "-property", "installationPath"], capture_output=True, text=True)
  install = found.stdout.strip().splitlines()
  if not install:
    return None
  script = "vcvarsarm64.bat" if arm64 else "vcvars64.bat"
  vcvars = Path(install[0], "VC", "Auxiliary", "Build", script)
  return vcvars if vcvars.exists() else None


def msvc_environment(vcvars):
  """Return the environment a vcvars script sets up, its names upper-cased as os.environ's are."""
  captured = subprocess.run(["cmd", "/d", "/c", "call", str(vcvars), ">nul", "&&", "set"],
                            capture_output=True, text=True)
  if captured.returncode != 0:
    sys.exit(f"run_tests.py: {vcvars} failed:\n{captured.stdout}{captured.stderr}")
  env = {}
  for line in captured.stdout.splitlines():
    name, sep, value = line.partition("=")
    if sep and name:
      env[name.upper()] = value
  return env


def base_environment(args):
  """The environment every command runs in: the compiler's, with python and pycache settled."""
  env = dict(os.environ)
  wants_msvc = os.name == "nt" and args.vcvars != "none" and not args.cxx and "CXX" not in env
  if wants_msvc and (args.vcvars != "auto" or shutil.which("cl") is None):
    vcvars = Path(args.vcvars) if args.vcvars != "auto" else find_vcvars()
    if vcvars is None:
      sys.exit("run_tests.py: no compiler given and no Visual Studio found; use --cxx")
    print(f"MSVC environment from {vcvars}")
    env = msvc_environment(vcvars)
  if args.frida_devkit:
    env["FRIDA_DEVKIT"] = str(Path(args.frida_devkit).resolve())
  env["PYTHONPYCACHEPREFIX"] = str(BUILD / "pycache")
  env.pop("REPLAY_RESULT", None)
  env.pop("REPLAY_RECORDING", None)
  env.pop("REPLAY_CHECKS", None)
  return python_on_path(env)


def case_environment(env, case, result):
  """The environment of one case's commands: the protocol's two variables, and its PYTHONPATH."""
  env = dict(env, REPLAY_RECORDING=str(case.recording_path), REPLAY_RESULT=str(result))
  if case.lang == "python":
    paths = [REPLAY / "python"] + [ROOT / "py" / item for item in case.code] + [ROOT / "py" / "loan"]
    env["PYTHONPATH"] = os.pathsep.join(str(p) for p in paths)
  return env


def native_command(command):
  """A recording's command with its program path in the system's own form.

  A recording writes paths with `/`, such as the README's
  `./build-test/replay_stack_implementation`; the path is normalised before
  it's run, as Replay's replay_run.py does. A bare name such as `python` is
  left for PATH to find.
  """
  program = command[0]
  if "/" in program or "\\" in program:
    program = os.path.normpath(program)
  return [program] + list(command[1:])


def controller_run(case, env, result, log):
  """Run a recording's view through its own commands, as REPLAY.md's controller does.

  The build, if any, runs first; a build that fails leaves the result it
  wrote, or none. The run goes through Replay's replay_run.py, which runs it
  again without check calls and checks the result against the exit status.
  """
  config, _ = read_recording(case.recording_path)
  view = config[case.view]
  cwd = ROOT / view.get("cwd", ".")
  env = case_environment(env, case, result)
  result.unlink(missing_ok=True)
  if view.get("build"):
    status = run_logged(native_command(view["build"]), env, log, cwd)
    if status != 0:
      outcome = read_result(result, "build", status)
      if outcome.status == "PASS":
        outcome.result = {"status": "ERROR", "reason": "inconsistent_result",
                          "message": f"build exited {status} with a PASS"}
        outcome.source = "controller"
      return outcome
  result.unlink(missing_ok=True)
  command = [sys.executable, REPLAY_RUN, "--recording", case.recording_path, "--result", result,
             "--checks", "--"] + native_command(view["run"])
  status = run_logged(command, env, log, cwd)
  return read_result(result, "replay_run.py", status)


def direct_run(case, env, result, log):
  """Run a Python recording's view with `python -m replay` alone, checking its exit status."""
  config, _ = read_recording(case.recording_path)
  view = config[case.view]
  env = case_environment(env, case, result)
  result.unlink(missing_ok=True)
  status = run_logged(native_command(view["run"]), env, log, ROOT / view.get("cwd", "."))
  outcome = read_result(result, "python -m replay", status)
  wanted = EXIT_STATUS.get(outcome.status)
  if outcome.source != "controller" and status != wanted:
    outcome.result = dict(outcome.result, status="ERROR", reason="inconsistent_result",
                          message=f"exited {status} with {outcome.status}, which exits {wanted}")
    outcome.source = "controller"
  return outcome


def run_cpp(cases, env, args, outcomes):
  """Configure, build and run the C++ cases: CTest's, then the helper's one at a time."""
  log = LOGS / "cpp.log"
  configure = ["cmake", "-S", ROOT, "-B", CPP_BUILD, "-G", args.generator]
  if args.cxx:
    configure.append(f"-DCMAKE_CXX_COMPILER={args.cxx}")
  print("C++: configuring")
  if run_logged(configure, env, log) != 0:
    for case in cases:
      outcomes[case.name] = Outcome({"status": "ERROR", "reason": "configure_failed",
                                     "message": f"see {log}"}, "controller")
    return
  print("C++: building")
  built = run_logged(["cmake", "--build", CPP_BUILD], env, log) == 0
  ctest_cases = [case for case in cases if case.runner == "ctest"]
  for case in ctest_cases:
    (CTEST_RESULTS / f"{case.name}.json").unlink(missing_ok=True)
  print(f"C++: ctest, {len(ctest_cases)} recordings" + ("" if built else " (the build failed)"))
  junit = CPP_BUILD / "ctest-junit.xml"
  junit.unlink(missing_ok=True)
  run_logged(["ctest", "--test-dir", CPP_BUILD, "-E", "^helper_", "-j", str(args.jobs),
              "--output-junit", junit], env, log)
  passed = ctest_passed(junit)
  for case in ctest_cases:
    outcome = read_result(CTEST_RESULTS / f"{case.name}.json", "ctest", passed.get(case.name))
    ctest_ok = passed.get(case.name)
    if outcome.source != "controller" and ctest_ok is not None and ctest_ok != (outcome.status == "PASS"):
      outcome.result = dict(outcome.result, status="ERROR", reason="inconsistent_result",
                            message=f"ctest {'passed' if ctest_ok else 'failed'} a {outcome.status}")
      outcome.source = "controller"
    outcomes[case.name] = outcome
  for case in (case for case in cases if case.runner == "helper"):
    print(f"C++: {case.name}, through its own commands")
    (LOGS / f"{case.name}.log").unlink(missing_ok=True)
    outcomes[case.name] = controller_run(case, env, RESULTS / f"{case.name}.json",
                                         LOGS / f"{case.name}.log")


def ctest_passed(junit):
  """Read CTest's JUnit report: whether each test passed, by name."""
  try:
    tree = ElementTree.parse(junit)
  except (OSError, ElementTree.ParseError):
    return {}
  passed = {}
  for testcase in tree.iter("testcase"):
    failed = testcase.find("failure") is not None or testcase.get("status") not in (None, "run")
    passed[testcase.get("name")] = not failed
  return passed


def run_python(cases, env, args, outcomes):
  """Run the Python cases, several at a time."""
  print(f"Python: {len(cases)} recordings")

  def run(case):
    """Run one Python case through its runner."""
    log = LOGS / f"{case.name}.log"
    log.unlink(missing_ok=True)
    result = RESULTS / f"{case.name}.json"
    if case.runner == "direct":
      return case.name, direct_run(case, env, result, log)
    return case.name, controller_run(case, env, result, log)

  with ThreadPoolExecutor(max_workers=args.jobs) as pool:
    for name, outcome in pool.map(run, cases):
      outcomes[name] = outcome


def describe(outcome):
  """A result's status, reason and place, in one short string."""
  result = outcome.result
  text = result.get("status") or "?"
  if result.get("reason"):
    text += f" {result['reason']}"
  if result.get("interaction") is not None:
    text += f" @{result['interaction']}"
    if result.get("call") is not None:
      text += f".{result['call']}"
  return text


def summarise(cases, outcomes):
  """Print each case's expected and actual outcome; return how many differ."""
  differing = 0
  width = max(len(case.name) for case in cases)
  print()
  for case in cases:
    outcome = outcomes.get(case.name)
    if outcome is None:
      continue
    _, records = read_recording(case.recording_path)
    diffs = differences(case, outcome, records)
    differing += bool(diffs)
    expected = case.expect["status"] + (f" {case.expect['reason']}" if "reason" in case.expect else "")
    mark = "ok  " if not diffs else "DIFF"
    print(f"{mark} {case.name:<{width}}  expected {expected:<32} got {describe(outcome)}")
    for diff in diffs:
      print(f"       {diff}")
    if diffs and outcome.result.get("message"):
      print(f"       message: {outcome.result['message']}")
  return differing


def parse_arguments():
  """Parse the command line."""
  parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
  parser.add_argument("--langs", default="cpp,python", help="languages to run: cpp, python or both")
  parser.add_argument("--jobs", type=int, default=os.cpu_count() or 4, help="parallel runs")
  parser.add_argument("--cxx", help="the C++ compiler, for CMAKE_CXX_COMPILER")
  parser.add_argument("--generator", default="Ninja", help="a single-config CMake generator")
  parser.add_argument("--vcvars", default="auto", help="Windows: auto, none, or a vcvars script")
  parser.add_argument("--frida-devkit", help="frida-gum's devkit, instead of Replay's download")
  parser.add_argument("--clean", action="store_true", help="delete build/ first")
  return parser.parse_args()


def main():
  """Build and run every case, print the summary, and exit 1 if any outcome differs."""
  args = parse_arguments()
  langs = set(args.langs.split(","))
  if args.clean and BUILD.exists():
    shutil.rmtree(BUILD)
  RESULTS.mkdir(parents=True, exist_ok=True)
  LOGS.mkdir(parents=True, exist_ok=True)
  (LOGS / "cpp.log").unlink(missing_ok=True)
  cases = [case for case in load_cases(ROOT / "cases.json") if case.lang in langs]
  env = base_environment(args)
  started = time.monotonic()
  outcomes = {}
  if "cpp" in langs:
    run_cpp([case for case in cases if case.lang == "cpp"], env, args, outcomes)
  if "python" in langs:
    run_python([case for case in cases if case.lang == "python"], env, args, outcomes)
  differing = summarise(cases, outcomes)
  print(f"\n{len(cases) - differing} of {len(cases)} outcomes as expected, {differing} differ"
        f" ({time.monotonic() - started:.0f} s; logs in {LOGS.relative_to(ROOT)})")
  sys.exit(1 if differing else 0)


if __name__ == "__main__":
  main()
