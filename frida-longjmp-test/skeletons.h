// Code under test for the "not implemented, without C++ exceptions" test.
// Array's functions are skeletons, apart from its constructor, capacity() and
// fill(); Stack is written on top of it, except pop().
#pragma once

#include <string>

#ifdef _WIN32
#define SK_API __declspec(dllexport)
#else
#define SK_API __attribute__((visibility("default")))
#endif

// The not-implemented signal, as a plain call instead of a C++ exception.  A
// Replay harness sets replay_handler, which jumps back to the hook that called
// the function; without a harness, replay_not_implemented() aborts.
extern "C" SK_API void (*replay_handler)();
extern "C" [[noreturn]] SK_API void replay_not_implemented();

// A by-value argument type with a destructor, counting its live objects.
struct Tag {
  explicit Tag(const char* text);
  Tag(const Tag& other);
  ~Tag();
  std::string text;
};
extern "C" SK_API int tag_live();

struct Array {
  explicit Array(int n);
  int size() const noexcept;  // skeleton, noexcept
  int get(int i) const;       // skeleton
  void set(int i, int v);     // skeleton, returns nothing
  int label(Tag tag) const;   // skeleton, by-value argument with a destructor
  int capacity() const;       // written
  void fill(int v);           // written; calls set()
  int n;
};

struct Stack {
  explicit Stack(int n);
  void push(int v);
  int top() const;
  int room() const noexcept;
  int named(const char* text) const;
  int pop();  // skeleton, called directly by the harness
  Array a;
  int count;
};

extern "C" {
SK_API int case_noexcept();
SK_API int case_get();
SK_API int case_label();
SK_API int case_written();
SK_API int case_surface();
SK_API int case_crossing();
SK_API int case_loop();
}
