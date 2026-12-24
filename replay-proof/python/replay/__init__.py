"""Replay for Python, as the proof builds it (REPLAY.md).

Code under test imports this package only for the not-implemented signal,
which a function not yet written raises:

    import replay

    def get(self, i):
      raise replay.NotImplemented

Everything else here is test-only: ``python -m replay`` runs a recording.
"""


class NotImplemented(Exception):  # pylint: disable=redefined-builtin
  """The not-implemented signal: raised by a function not yet written.

  Replay's own type, not Python's NotImplementedError, which code also raises
  on purpose in abstract methods.
  """
