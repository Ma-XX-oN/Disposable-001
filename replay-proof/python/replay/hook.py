"""The implementation view's import hook (REPLAY.md "Playback").

A meta path finder in front of the normal one: when a module of the code under
test has executed, it replaces each function the recording names, on the
class that defines it, with a wrapper that calls Engine.intercept().  The
source carries no Replay markers, and nothing else is touched.  Once the
recording's imports have run, Engine.wrap() also wraps, through their names,
any function the hook didn't reach.
"""

import functools
import importlib.abc
import importlib.machinery
import os
import sys


def wrap_function(cls, attr, fid, engine):
  """Replace cls.attr with a wrapper that routes calls to engine.intercept(), once."""
  original = vars(cls).get(attr)
  if original is None or hasattr(original, '__replay_original__'):
    return

  @functools.wraps(original)
  def wrapper(obj, *args, **kwargs):
    return engine.intercept(fid, original, obj, args, kwargs)
  wrapper.__replay_original__ = original
  setattr(cls, attr, wrapper)


def wrap_module(module, engine, ids):
  """Wrap the functions in `ids` that `module`'s own classes define.

  An identifier such as Stack.push or kinds.Kinds.label names the class by
  its last part before the function's.
  """
  for fid in ids:
    parts = fid.split('.')
    if len(parts) < 2:
      continue
    cls = getattr(module, parts[-2], None)
    if isinstance(cls, type) and cls.__module__ == module.__name__:
      wrap_function(cls, parts[-1], fid, engine)


class _Loader(importlib.abc.Loader):
  """Runs the real loader, then wraps the module's named functions."""

  def __init__(self, inner, engine, ids):
    self.inner, self.engine, self.ids = inner, engine, ids

  def create_module(self, spec):
    return self.inner.create_module(spec)

  def exec_module(self, module):
    self.inner.exec_module(module)
    wrap_module(module, self.engine, self.ids)


class _Finder(importlib.abc.MetaPathFinder):
  """Finds modules as usual; those under the code under test's root get _Loader."""

  def __init__(self, root, engine, ids):
    self.root, self.engine, self.ids = root, engine, ids

  def find_spec(self, fullname, path, target=None):
    spec = importlib.machinery.PathFinder.find_spec(fullname, path)
    if spec is None or not spec.origin or not os.path.abspath(spec.origin).startswith(self.root):
      return None
    spec.loader = _Loader(spec.loader, self.engine, self.ids)
    return spec


def install(root, engine, ids):
  """Install the hook for modules under `root`; must run before they're imported."""
  sys.meta_path.insert(0, _Finder(root, engine, ids))
