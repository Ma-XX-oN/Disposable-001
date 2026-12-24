"""The implementation view's import hook (REPLAY.md "Playback").

A meta path finder in front of the normal one: when a module of the code under
test has executed, it replaces each function the recording names, on the
class that defines it, with a wrapper that calls Engine.intercept().  The
source carries no Replay markers, and nothing else is touched.
"""

import functools
import importlib.abc
import importlib.machinery
import os
import sys


def wrap_module(module, engine, ids):
  """Wrap the functions in `ids` that `module`'s own classes define."""
  for fid in ids:
    cls_name, _, attr = fid.rpartition('.')
    cls = getattr(module, cls_name, None)
    if not isinstance(cls, type) or cls.__module__ != module.__name__:
      continue
    original = vars(cls).get(attr)
    if original is None or hasattr(original, '__replay_original__'):
      continue

    def make(fid, original):
      @functools.wraps(original)
      def wrapper(obj, *args, **kwargs):
        return engine.intercept(fid, original, obj, args, kwargs)
      wrapper.__replay_original__ = original
      return wrapper

    setattr(cls, attr, make(fid, original))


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
