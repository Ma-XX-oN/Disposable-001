// Each case_* function constructs one or more hooked objects in a different
// way and returns a value the driver checks, so a broken hook shows up.
#include "cases.h"

#include <memory>
#include <new>
#include <vector>

Array::Array(int n) : n(n) {}
int Array::get() const { return n; }
Holder::Holder(int n) : a(n) {}
Derived::Derived(int n) : Array(n) {}
Pooled::Pooled(int n) : n(n) {}
void* Pooled::operator new(std::size_t size) { return ::operator new(size); }
void Pooled::operator delete(void* p) noexcept { ::operator delete(p); }
Wide::Wide(int n) : n(n) {}

/** Used as a new-initializer: constructs an Array and allocates in between
 *  the outer new's allocation and its constructor call. */
static int helper_allocating() {
  Array tmp(20);
  int* q = new int(5);
  int r = *q + tmp.n;
  delete q;
  return r;
}

/** Returns the new-expression's result directly (a tail-call candidate). */
CASES_API Array* return_new_array(int n) { return new Array(n); }

CASES_API int case_plain_local() {
  Array a(1);
  return a.n;
}

CASES_API int case_new_expr() {
  Array* p = new Array(2);
  int r = p->n;
  delete p;
  return r;
}

CASES_API int case_member_local() {
  Holder h(3);
  return h.a.n;
}

CASES_API int case_member_new() {
  Holder* h = new Holder(4);
  int r = h->a.n;
  delete h;
  return r;
}

CASES_API int case_base_new() {
  Derived* d = new Derived(5);
  int r = d->n;
  delete d;
  return r;
}

CASES_API int case_array_new() {
  Array* p = new Array[2]{Array(6), Array(7)};
  int r = p[0].n + p[1].n;
  delete[] p;
  return r;
}

CASES_API int case_placement() {
  alignas(Array) unsigned char buf[sizeof(Array)];
  Array* p = new (buf) Array(8);
  int r = p->n;
  p->~Array();
  return r;
}

CASES_API int case_nothrow_new() {
  Array* p = new (std::nothrow) Array(9);
  int r = p->n;
  delete p;
  return r;
}

CASES_API int case_make_unique() {
  auto p = std::make_unique<Array>(10);
  return p->n;
}

CASES_API int case_make_shared() {
  auto p = std::make_shared<Array>(11);
  return p->n;
}

CASES_API int case_vector_emplace() {
  std::vector<Array> v;
  v.reserve(1);
  v.emplace_back(12);
  return v[0].n;
}

CASES_API int case_class_new() {
  Pooled* p = new Pooled(13);
  int r = p->n;
  delete p;
  return r;
}

CASES_API int case_aligned_new() {
  Wide* p = new Wide(14);
  int r = p->n;
  delete p;
  return r;
}

CASES_API int case_new_allocating_arg() {
  Array* p = new Array(helper_allocating());
  int r = p->n;
  delete p;
  return r;
}

CASES_API int case_getter() {
  Array a(16);
  return a.get() + a.get();
}

CASES_API int case_returned_new() {
  Array* p = return_new_array(15);
  int r = p->n;
  delete p;
  return r;
}
