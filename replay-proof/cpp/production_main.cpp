// Production: the shipped program, fully optimised, with nothing from Replay.

#include <cstdio>

#include "stack.h"

int main() {
  Stack s(10);
  s.push(3);
  s.push(5);
  int a = s.peek();
  int b = s.pop();
  int c = s.pop();
  std::printf("%d %d %d\n", a, b, c);
  return (a == 5 && b == 5 && c == 3) ? 0 : 1;
}
