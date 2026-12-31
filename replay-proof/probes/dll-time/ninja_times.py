"""Scratch: where a Ninja build's time went, from its .ninja_log.

Usage: python ninja_times.py <build-dir> [first-line]
Reads <build-dir>/.ninja_log, from line first-line on (1-based, default 1:
the whole log; give the log's line count + 1 from before a rebuild to see
only that rebuild's steps). Each build edge is counted once, though Ninja
logs each of its outputs (a DLL and its import library share one link).
Prints the edges and the summed time of each kind of step, and the build's
span (first start to last end), which, with parallel jobs, is less than the
sum.
"""

import collections
import os
import sys


def kind(path):
  low = path.lower()
  if low.endswith(('.obj', '.o')):
    return 'compile'
  if low.endswith(('.dll', '.so', '.dylib')) or '.so.' in low:
    return 'link shared library'
  if low.endswith('.exe') or (low.startswith('bin/') and '.' not in os.path.basename(low)):
    return 'link program'
  return 'other (calibration, generated headers, import libraries)'


def main():
  build = sys.argv[1]
  first = int(sys.argv[2]) if len(sys.argv) > 2 else 1
  lines = open(os.path.join(build, '.ninja_log'), encoding='utf-8').read().splitlines()
  edges = {}
  for line in lines[first - 1:]:
    if line.startswith('#') or not line.strip():
      continue
    fields = line.split('\t')
    start, end, path, digest = int(fields[0]), int(fields[1]), fields[3], fields[4]
    key = (start, end, digest)
    # Of an edge's outputs, keep the one that says most about its kind.
    rank = {'link shared library': 0, 'link program': 1, 'compile': 2}.get(kind(path), 3)
    if key not in edges or rank < edges[key][0]:
      edges[key] = (rank, kind(path), end - start)
  if not edges:
    print('no steps')
    return 1
  totals = collections.Counter()
  counts = collections.Counter()
  for _, k, ms in edges.values():
    totals[k] += ms
    counts[k] += 1
  span = max(e for _, e, _ in edges) - min(s for s, _, _ in edges)
  for k in sorted(totals, key=lambda x: -totals[x]):
    print(f'{k:58} {counts[k]:5} steps {totals[k] / 1000:9.1f} s')
  print(f'{"all steps":58} {len(edges):5} steps {sum(totals.values()) / 1000:9.1f} s')
  print(f'{"span, first start to last end":58} {"":11} {span / 1000:9.1f} s')
  return 0


if __name__ == '__main__':
  sys.exit(main())
