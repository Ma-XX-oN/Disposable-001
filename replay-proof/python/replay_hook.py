"""Replay's production stub.

This is the only Replay code that ships with the program.  `@replay` returns
the function unchanged unless a test harness installed a Replay engine before
the decorated module was imported, so production pays nothing per call.
"""

_engine = None


def install(engine):
  """Install a test engine; must run before the code under test is imported."""
  global _engine
  _engine = engine


def replay(fn):
  """Mark an API function as a Replay interception point."""
  if _engine is None:
    return fn
  return _engine.wrap(fn)
