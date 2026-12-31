"""Worker: an API under test that calls its dependency, and a callback it's given, on threads it starts
and waits for (stage 3g): REPLAY.md's deterministic case of concurrent code."""

import concurrent.futures
import threading


class Calc:
  """A dependency: doubles a number."""

  def __init__(self):
    pass

  def twice(self, x):
    """2 * x."""
    return 2 * x


class Tally:
  """A callback object: keeps the sum of what it hears."""

  def __init__(self):
    self.sum = 0

  def heard(self, value):
    """Adds value to the sum."""
    self.sum += value

  def total(self):
    """The sum of the values heard."""
    return self.sum


class Worker:
  """Calls a Calc, or a Tally it's given, on a thread it starts, and waits for it."""

  def __init__(self, calc):
    self.calc = calc

  def twice_on_thread(self, x):
    """calc.twice(x), called on a thread this joins."""
    out = []
    t = threading.Thread(target=lambda: out.append(self.calc.twice(x)))
    t.start()
    t.join()
    return out[0]

  def twice_async(self, x):
    """calc.twice(x), called by a thread pool, its future waited for."""
    with concurrent.futures.ThreadPoolExecutor(max_workers=1) as pool:
      return pool.submit(self.calc.twice, x).result()

  def tell_on_thread(self, tally, value):
    """Calls tally.heard(value) on a thread this joins."""
    t = threading.Thread(target=tally.heard, args=(value,))
    t.start()
    t.join()
