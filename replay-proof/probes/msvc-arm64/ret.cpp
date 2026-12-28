// Where a class result goes with MSVC on arm64: in registers, or through a
// hidden pointer, and in which register that pointer comes, for a member
// function and for a free function. probe.py prints each function's code.
struct Big { long long a, b, c; };                           // 24 bytes, trivially copyable
struct Small8 { long long a; };                              // 8 bytes, trivially copyable
struct Small16 { long long a, b; };                          // 16 bytes, trivially copyable
struct Ctor8 { Ctor8(long long v) : a(v) {} long long a; };  // 8 bytes, a constructor of its own
struct Copy8 { Copy8(long long v) : a(v) {} Copy8(const Copy8&); long long a; };  // a copy constructor of its own
struct Dtor8 { long long a; ~Dtor8(); };                     // 8 bytes, a destructor of its own

struct Foo {
  long long k;
  Big big() const;
  Small8 small8() const;
  Small16 small16() const;
  Ctor8 ctor8() const;
  Copy8 copy8() const;
  Dtor8 dtor8() const;
};

Big Foo::big() const { return Big{k, 2, 3}; }
Small8 Foo::small8() const { return Small8{k}; }
Small16 Foo::small16() const { return Small16{k, 2}; }
Ctor8 Foo::ctor8() const { return Ctor8(k); }
Copy8 Foo::copy8() const { return Copy8(k); }
Dtor8 Foo::dtor8() const { return Dtor8{k}; }
Big free_big(long long k) { return Big{k, 2, 3}; }
Small8 free_small8(long long k) { return Small8{k}; }
Small16 free_small16(long long k) { return Small16{k, 2}; }
Ctor8 free_ctor8(long long k) { return Ctor8(k); }
Copy8 free_copy8(long long k) { return Copy8(k); }
Dtor8 free_dtor8(long long k) { return Dtor8{k}; }
