// How MSVC on arm64 passes a class by value, in registers or by address, and
// whether the function called destroys it. probe.py prints each function's
// code: a by-address argument is loaded through its register.
struct Token { long long id; ~Token(); };                       // 8 bytes, a destructor of its own
struct Lease { long long id; Lease(const Lease&); ~Lease(); };  // 8 bytes, a copy constructor of its own
struct Plain8 { long long id; };                                // 8 bytes, trivially copyable
struct Plain24 { long long a, b, c; };                          // 24 bytes, trivially copyable

long long take_token(Token t) { return t.id; }
long long take_lease(Lease l) { return l.id; }
long long take_plain8(Plain8 p) { return p.id; }
long long take_plain24(Plain24 p) { return p.c; }
