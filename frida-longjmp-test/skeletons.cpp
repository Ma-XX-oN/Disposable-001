#include "skeletons.h"

#include <cstdio>
#include <cstdlib>

void (*replay_handler)() = nullptr;

void replay_not_implemented() {
  if (replay_handler) replay_handler();
  std::fputs("not implemented\n", stderr);
  std::abort();
}

static int g_tag_live = 0;
Tag::Tag(const char* t) : text(t) { ++g_tag_live; }
Tag::Tag(const Tag& o) : text(o.text) { ++g_tag_live; }
Tag::~Tag() { --g_tag_live; }
int tag_live() { return g_tag_live; }

Array::Array(int n) : n(n) {}
int Array::size() const noexcept { replay_not_implemented(); }
int Array::get(int) const { replay_not_implemented(); }
void Array::set(int, int) { replay_not_implemented(); }
int Array::label(Tag) const { replay_not_implemented(); }
int Array::capacity() const { return n; }
void Array::fill(int v) {
  for (int i = 0; i < n; ++i) set(i, v);
}

Stack::Stack(int n) : a(n), count(0) {}
void Stack::push(int v) {
  a.set(count, v);
  ++count;
}
int Stack::top() const { return a.get(count - 1); }
int Stack::room() const noexcept { return a.size() - count; }
int Stack::named(const char* text) const { return a.label(Tag(text)); }
int Stack::pop() { replay_not_implemented(); }

// The cases the driver calls, each as a top-level call.
int case_noexcept() {  // a noexcept function calls a noexcept skeleton
  Stack s(4);
  return s.room();
}
int case_get() {  // two void skeletons, then one returning a value
  Stack s(4);
  s.push(7);
  s.push(9);
  return s.top();
}
int case_label() {  // a skeleton taking an argument with a destructor by value
  Stack s(4);
  return s.named("abc");
}
int case_written() {  // a written function runs for real
  Array a(5);
  return a.capacity();
}
int case_surface() {  // a skeleton the harness reaches with no hook between
  Stack s(4);
  s.push(1);
  return s.pop();
}
int case_crossing() {  // the signal passes two hooks on its way to the harness
  Array a(3);
  a.fill(8);
  return a.n;
}
int case_loop() {  // many played-back calls in a row
  Stack s(1000);
  for (int i = 0; i < 1000; ++i) s.push(i);
  return s.count;
}
