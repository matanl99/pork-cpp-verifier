// Virtuella anrop under konstruktion och rivning (STN-115): den dynamiska
// typen är klassen som byggs, så ett anrop till en ren virtuell funktion når
// ingen implementation ([class.abstract]/6). Objekten byggs utanför Stone
// (i kompositionsroten), men konstruktorn som körs var Stone. Hittat i en
// granskning (stödmatrisen, false_stone_pure_virtual_ctor).

struct Port {
  // rules: STN-52
  // expect: stone
  virtual ~Port() = default;
  virtual unsigned get() const = 0;
};

struct Direct : Port {
  unsigned cached;
  // rules: STN-115
  // expect: not-stone: calls pure virtual 'Port::get' on the object under construction or destruction
  Direct() : cached(0) { cached = get(); }
};

struct InInitializer : Port {
  unsigned cached;
  // rules: STN-115
  // expect: not-stone: calls pure virtual 'Port::get' on the object under construction or destruction
  InInitializer() : cached(get()) {}
};

struct ViaHelper : Port {
  unsigned cached;
  // rules: STN-115
  // expect: not-stone: calls pure virtual 'Port::get' on the object under construction or destruction
  ViaHelper() : cached(0) { cached = helper(); }
  // Utanför konstruktorn är anropet en vanlig dispatch.
  // rules: STN-115, STN-52
  // expect: stone: assuming dispatch Port::get
  unsigned helper() const { return get(); }
};

struct InDestructor : Port {
  unsigned cached = 0;
  // rules: STN-115
  // expect: not-stone: calls pure virtual 'Port::get' on the object under construction or destruction
  ~InDestructor() override { cached = get(); }
};

// Objektet som argument till en fri funktion. read själv är en vanlig dispatch.
// rules: STN-115, STN-52
// expect: stone: assuming dispatch Port::get
unsigned read(const Port& p) { return p.get(); }

struct ViaFree : Port {
  unsigned cached;
  // rules: STN-115
  // expect: not-stone: calls pure virtual 'Port::get' on the object under construction or destruction
  ViaFree() : cached(0) { cached = read(*this); }
};

struct ViaFreeCast : Port {
  unsigned cached;
  // rules: STN-115
  // expect: not-stone: calls pure virtual 'Port::get' on the object under construction or destruction
  ViaFreeCast() : cached(0) { cached = read(static_cast<const Port&>(*this)); }
};

// Objektet kan väljas i ett villkorsuttryck i den anropade funktionen.
// rules: STN-115, STN-52
// expect: stone: assuming dispatch Port::get
unsigned pick(const Port& a, const Port& b, bool c) { return (c ? a : b).get(); }

struct ViaConditional : Port {
  unsigned cached;
  // rules: STN-115
  // expect: not-stone: calls pure virtual 'Port::get' on the object under construction or destruction
  explicit ViaConditional(const Port& other) : cached(0) { cached = pick(*this, other, true); }
};

// Objektet som argument till ett dispatchande anrop: implementationerna är
// inte kända här.
struct Observer {
  // rules: STN-52
  // expect: stone
  virtual ~Observer() = default;
  virtual unsigned notify(const Port& p) = 0;
};
struct Reader final : Observer {
  // rules: STN-52
  // expect: stone: assuming dispatch Port::get
  unsigned notify(const Port& p) override { return p.get(); }
};
struct ViaDispatch : Port {
  unsigned cached;
  // rules: STN-115
  // expect: not-stone: passes the object under construction or destruction to the dispatching call 'Observer::notify'
  explicit ViaDispatch(Observer& o) : cached(0) { cached = o.notify(*this); }
};

// En definierad överskuggning i klassen följs: den anropar en ren virtuell.
struct ViaOverrider : Port {
  unsigned cached;
  // rules: STN-115
  // expect: not-stone: calls pure virtual 'ViaOverrider::raw' on the object under construction or destruction
  // expect-warning: calls virtual 'get' in a constructor; overrides in derived classes are not called (C.82)
  ViaOverrider() : cached(0) { cached = get(); }
  // rules: STN-52
  // expect: stone: assuming dispatch ViaOverrider::raw
  unsigned get() const override { return raw(); }
  virtual unsigned raw() const = 0;
};

// En definierad virtuell funktion i klassen själv: definierat.
struct WithDefault {
  unsigned cached;
  // rules: STN-52
  // expect: stone
  virtual ~WithDefault() = default;
  // rules: STN-115
  // expect: stone
  virtual unsigned get() const { return 1; }
  // rules: STN-115
  // expect: stone
  // expect-warning: calls virtual 'get' in a constructor; overrides in derived classes are not called (C.82)
  WithDefault() : cached(0) { cached = get(); }
};

struct DirectImpl final : Direct {
  // rules: STN-52
  // expect: stone
  unsigned get() const override { return 7; }
};
struct InInitializerImpl final : InInitializer {
  // rules: STN-52
  // expect: stone
  unsigned get() const override { return 7; }
};
struct ViaHelperImpl final : ViaHelper {
  // rules: STN-52
  // expect: stone
  unsigned get() const override { return 7; }
};
struct InDestructorImpl final : InDestructor {
  // rules: STN-52
  // expect: stone
  unsigned get() const override { return 7; }
};
struct ViaFreeImpl final : ViaFree {
  // rules: STN-52
  // expect: stone
  unsigned get() const override { return 7; }
};
struct ViaFreeCastImpl final : ViaFreeCast {
  // rules: STN-52
  // expect: stone
  unsigned get() const override { return 7; }
};
struct ViaConditionalImpl final : ViaConditional {
  // rules: STN-115
  // expect: not-stone: calls non-stone 'ViaConditional::ViaConditional'
  explicit ViaConditionalImpl(const Port& other) : ViaConditional(other) {}
  // rules: STN-52
  // expect: stone
  unsigned get() const override { return 7; }
};
struct ViaDispatchImpl final : ViaDispatch {
  // rules: STN-115
  // expect: not-stone: calls non-stone 'ViaDispatch::ViaDispatch'
  explicit ViaDispatchImpl(Observer& o) : ViaDispatch(o) {}
  // rules: STN-52
  // expect: stone
  unsigned get() const override { return 7; }
};
struct ViaOverriderImpl final : ViaOverrider {
  // rules: STN-52
  // expect: stone
  unsigned raw() const override { return 7; }
};
struct WithDefaultImpl final : WithDefault {
  // rules: STN-52
  // expect: stone
  unsigned get() const override { return 7; }
};

#ifdef PORK_RUN
#include <pork/run.hpp>
struct Fixed final : Port {
  unsigned get() const override { return 7; }
};
PORK_RUN_CASES(
    {"Direct::Direct", [] { DirectImpl d; return d.cached == 7 ? 0 : 1; }},
    {"InInitializer::InInitializer", [] { InInitializerImpl d; return d.cached == 7 ? 0 : 1; }},
    {"ViaHelper::ViaHelper", [] { ViaHelperImpl d; return d.cached == 7 ? 0 : 1; }},
    {"InDestructor::~InDestructor", [] { { InDestructorImpl d; } return 0; }},
    {"ViaFree::ViaFree", [] { ViaFreeImpl d; return d.cached == 7 ? 0 : 1; }},
    {"ViaFreeCast::ViaFreeCast", [] { ViaFreeCastImpl d; return d.cached == 7 ? 0 : 1; }},
    {"ViaConditional::ViaConditional", [] { Fixed o; ViaConditionalImpl d(o); return d.cached == 7 ? 0 : 1; }},
    {"ViaDispatch::ViaDispatch", [] { Reader r; ViaDispatchImpl d(r); return d.cached == 7 ? 0 : 1; }},
    {"ViaOverrider::ViaOverrider", [] { ViaOverriderImpl d; return d.cached == 7 ? 0 : 1; }},
    {"WithDefault::WithDefault", [] { WithDefaultImpl d; return d.cached == 1 ? 0 : 1; }})
#endif
