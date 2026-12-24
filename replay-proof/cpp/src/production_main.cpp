// Production: the shipped program, optimised, with nothing from Replay.

#include <cstdio>

#include "stack.h"

int main() {
  Stack s(10);
  s.push(3);
  s.push(5);
  int a = s.pop();
  int b = s.pop();
  std::printf("%d %d\n", a, b);
  return (a == 5 && b == 3) ? 0 : 1;
}
