// Code under test for the "new T(...) or T(...)?" test.  Array, Pooled and
// Wide are the intercepted APIs: their constructors are hooked.  Holder and
// Derived are ordinary code that constructs an Array inside itself, sized
// so that a heap-allocated Holder or Derived has the same size as an Array.
#pragma once

#include <cstddef>

#ifdef _WIN32
#define CASES_API extern "C" __declspec(dllexport)
#else
#define CASES_API extern "C" __attribute__((visibility("default")))
#endif

struct Array {
  explicit Array(int n);
  int get() const;  // a function shorter than frida-gum's patch at -O2
  int n;
};

struct Holder {  // an Array as its first and only member
  explicit Holder(int n);
  Array a;
};

struct Derived : Array {  // an Array as its only base
  explicit Derived(int n);
};

struct Pooled {  // has its own allocation function
  explicit Pooled(int n);
  static void* operator new(std::size_t size);
  static void operator delete(void* p) noexcept;
  int n;
};

struct alignas(32) Wide {  // over-aligned: uses the aligned operator new
  explicit Wide(int n);
  int n;
};
