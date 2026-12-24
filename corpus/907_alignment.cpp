typedef int aint __attribute__((aligned(64)));
using Aligned __attribute__((aligned(64))) = int;
// rules: STN-246
// expect: not-stone: unsupported alignment promise 'aligned'
int through_pointer(const aint* p) { return p ? *p : 0; }
// rules: STN-246
// expect: not-stone: unsupported alignment promise 'aligned'
int call() { int x = 1; return through_pointer(&x); }
// rules: STN-246
// expect: not-stone: unsupported alignment promise 'aligned'
int through_reference(int& x) { aint& r = x; return r; }
// rules: STN-246
// expect: not-stone: unsupported alignment promise 'aligned'
int through_alias(Aligned& x) { return x; }
// rules: STN-246
// expect: not-stone: unsupported alignment promise 'align_value'
int local(int& x) { int* __attribute__((align_value(64))) p = &x; return *p; }
typedef int* __attribute__((align_value(64))) aptr;
// rules: STN-246
// expect: not-stone: unsupported alignment promise 'align_value'
int param(aptr p) { return p ? *p : 0; }
// rules: STN-246
// expect: not-stone: unsupported alignment promise 'align_value'
int use() { int x = 1; return param(&x); }
struct alignas(64) Wide { int i; };
// rules: STN-246
// expect: stone
int aligned_object() { alignas(64) int x = 1; Wide w{x}; return w.i; }
struct Holder { aint value; };
// rules: STN-246
// expect: not-stone: unsupported alignment promise 'aligned'
int field(const Holder& h) { return h.value; }
// rules: STN-246
// expect: not-stone: unsupported alignment promise 'aligned'
aint result() { return 1; }
// rules: STN-246
// expect: not-stone: unsupported alignment promise 'aligned'
int cast_ref(int& x) { return static_cast<aint&>(x); }
template<class T> struct Wrapper { int i; };
// rules: STN-246
// expect: not-stone: unsupported alignment promise 'aligned'
int argument(const Wrapper<aint>& w) { return w.i; }
// rules: STN-246
// expect: not-stone: unsupported alignment promise 'align_value'
int marked(int* __attribute__((align_value(64))) p) { return p ? *p : 0; }
