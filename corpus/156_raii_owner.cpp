// RAII med ett ägande pekarfält (STN-106): klassen tar objektet i
// konstruktorn (new), släpper det i destruktorn (delete) och gör allt annat
// med det inuti klassen. Då är klassen en värdetyp, och lånemodellen
// behandlar fältet som en std::unique_ptr: *f och f-> lånar det klassen äger,
// och tomhet följs som i STN-89 (new = inte null, nullptr och
// std::exchange(o.f, nullptr) = null för o.f). Allt annat underkänns.
#include <utility>
#include <vector>

struct Resource {
  int value;
};

class Owner {
 public:
  // rules: STN-106
  // expect: stone: assuming
  explicit Owner(int value) : resource_(new Resource{value}) {}
  // rules: STN-106
  // expect: stone
  Owner() : resource_(nullptr) {}
  // rules: STN-106
  // expect: stone: assuming
  ~Owner() { delete resource_; }
  Owner(const Owner&) = delete;
  Owner& operator=(const Owner&) = delete;
  // rules: STN-106
  // expect: stone: assuming
  Owner(Owner&& other) noexcept : resource_(std::exchange(other.resource_, nullptr)) {}
  Owner& operator=(Owner&&) = delete;

  // rules: STN-106
  // expect: stone
  bool has_resource() const { return resource_ != nullptr; }
  // rules: STN-106
  // expect: stone
  int read() const { return resource_ ? resource_->value : 0; }
  // rules: STN-106
  // expect: stone
  void write(int value) {
    if (resource_) resource_->value = value;
  }
  // rules: STN-106
  // expect: stone: requires non-empty 'this->resource_'
  int unchecked() const { return resource_->value; }
  // rules: STN-106
  // expect: stone: requires non-empty 'this->resource_'
  void bump() { (*resource_).value = (*resource_).value + 1; }
  // rules: STN-106
  // expect: stone
  bool empty() const { return !resource_; }

 private:
  Resource* resource_;
};

// rules: STN-106
// expect: stone
int read_through_reference(const Owner& owner) { return owner.read(); }

// rules: STN-106
// expect: stone
void write_through_reference(Owner& owner, int value) { owner.write(value); }

// rules: STN-106
// expect: stone: assuming
int scoped_owner(int initial, int updated) {
  Owner owner{initial};
  write_through_reference(owner, updated);
  return read_through_reference(owner);
}

// rules: STN-106
// expect: stone: assuming
int move_construct_owner(int value) {
  Owner source{value};
  Owner destination{std::move(source)};
  return destination.read();
}

// Källan används efter flytten: Owner har bara ägande fält, så tillståndet
// följs som för en unique_ptr (STN-108): en kontroll godtas.
// rules: STN-106, STN-108
// expect: stone: assuming
bool use_after_move(int value) {
  Owner source{value};
  Owner destination{std::move(source)};
  // analyzer: cplusplus.Move: the move constructor and move assignment set the owning field to null (STN-108)
  return !source.has_resource() && destination.read() == value;
}

// rules: STN-106, STN-89
// expect: stone: requires non-empty 'owner.resource_'
int unchecked_parameter(const Owner& owner) { return owner.unchecked(); }

// Elementet konstrueras i vektorn och förstörs med den.
// rules: STN-106
// expect: stone: assuming
int in_vector(int a) {
  std::vector<Owner> v;
  v.emplace_back(a);
  return v[0].read();
}

// Två ägande fält; det ena kan vara tomt.
class Pair {
 public:
  // rules: STN-106
  // expect: stone: assuming
  explicit Pair(int a) : first_(new Resource{a}), second_(nullptr) {}
  // rules: STN-106
  // expect: stone: assuming
  ~Pair() {
    delete first_;
    delete second_;
  }
  Pair(Pair&&) = delete;
  // rules: STN-106
  // expect: stone
  int sum() const { return (first_ ? first_->value : 0) + (second_ ? second_->value : 0); }

 private:
  Resource* first_;
  Resource* second_;
};

// rules: STN-106
// expect: stone: assuming
int pair_sum(int a) {
  Pair p{a};
  return p.sum();
}

// f: metoder på det ägda objektet anropas genom fältet. En const-metod i en
// const-metod läser (n_->sum(), (*n_).sum()); en icke-const metod skriver
// genom fältet i en icke-const metod.
struct Counter {
  int a;
  int b;
  // rules: STN-106
  // expect: stone
  int sum() const { return a + b; }
  // rules: STN-106
  // expect: stone
  void clear() {
    a = 0;
    b = 0;
  }
};

class Calls {
 public:
  // rules: STN-106
  // expect: stone: assuming
  Calls(int a, int b) : c_(new Counter{a, b}) {}
  // rules: STN-106
  // expect: stone: assuming
  ~Calls() { delete c_; }
  Calls(Calls&&) = delete;
  // rules: STN-106
  // expect: stone
  int total() const { return c_ ? c_->sum() : 0; }
  // rules: STN-106
  // expect: stone
  int total_deref() const { return c_ ? (*c_).sum() : 0; }
  // rules: STN-106, STN-89
  // expect: stone: requires non-empty 'this->c_'
  int unchecked() const { return c_->sum(); }
  // rules: STN-106
  // expect: stone
  void reset() {
    if (c_) c_->clear();
  }

 private:
  Counter* c_;
};

// f: fält i det ägda objektet som vägar (f->v, *f): lånemodellen följer
// lånen in i det, som för en unique_ptr.
struct Bag {
  std::vector<int> v;
  // rules: STN-106
  // expect: stone: assuming
  void grow() { v.push_back(1); }
};

void with_bag(Bag& b, int x);

class OwnsBag {
 public:
  // rules: STN-106
  // expect: stone: assuming
  OwnsBag() : b_(new Bag{}) {}
  // rules: STN-106
  // expect: stone: assuming
  ~OwnsBag() { delete b_; }
  OwnsBag(OwnsBag&&) = delete;
  // rules: STN-106
  // expect: stone: assuming
  void push(int x) {
    if (b_) b_->v.push_back(x);
  }
  // rules: STN-106
  // expect: stone: assuming
  int set_first(int x) {
    if (!b_ || b_->v.empty()) return 0;
    int& r = b_->v[0];
    r = x;
    return r;
  }
  // rules: STN-106
  // expect: stone: assuming
  void pass(int x) {
    if (b_) with_bag(*b_, x);
  }
  // rules: STN-106, STN-62
  // expect: not-stone: loans: changes '*this.b_[*].v' while 'r' borrows '*this.b_[*].v[*]' and is used later
  int dangle() {
    if (!b_ || b_->v.empty()) return 0;
    int& r = b_->v[0];
    b_->grow();
    return r;
  }

 private:
  Bag* b_;
};

// rules: STN-106
// expect: stone: assuming
void with_bag(Bag& b, int x) { b.v.push_back(x); }

// rules: STN-106
// expect: stone: assuming
int calls_total(int a, int b) {
  Calls c{a, b};
  int before = c.total() + c.total_deref();
  c.reset();
  return before + c.total();
}

// --- Underkänns --------------------------------------------------------------

// a: det ägda är ingen värdetyp.
struct Linked {
  Linked* next;
};
class OwnsNonValue {
 public:
  // rules: STN-106
  // expect: not-stone: owns Linked
  OwnsNonValue() : p_(new Linked{nullptr}) {}
  // rules: STN-106
  // expect: not-stone: member of non-object type OwnsNonValue (field 'p_' of OwnsNo
  ~OwnsNonValue() { delete p_; }
  OwnsNonValue(OwnsNonValue&&) = delete;

 private:
  Linked* p_;
};

// b: fältet är publikt.
class PublicField {
 public:
  // rules: STN-106
  // expect: not-stone: 'p' is not private
  PublicField() : p(new Resource{1}) {}
  // rules: STN-106
  // expect: not-stone: 'p' is not private
  ~PublicField() { delete p; }
  PublicField(PublicField&&) = delete;
  Resource* p;
};

// b: en vän kommer åt fältet.
class WithFriend {
 public:
  // rules: STN-106
  // expect: not-stone: its class has friends
  WithFriend() : p_(new Resource{1}) {}
  // rules: STN-106
  // expect: not-stone: its class has friends
  ~WithFriend() { delete p_; }
  WithFriend(WithFriend&&) = delete;
  friend void steal(WithFriend& w);

 private:
  Resource* p_;
};
// rules: STN-106
// expect: not-stone: its class has friends
void steal(WithFriend& w) { w.p_ = nullptr; }

// b: en metod definierad utanför klassen syns inte i varje TU.
class OutOfLine {
 public:
  // rules: STN-106
  // expect: not-stone: member function 'read' is not defined in the class
  OutOfLine() : p_(new Resource{1}) {}
  // rules: STN-106
  // expect: not-stone: member function 'read' is not defined in the class
  ~OutOfLine() { delete p_; }
  OutOfLine(OutOfLine&&) = delete;
  int read() const;

 private:
  Resource* p_;
};
// rules: STN-106
// expect: not-stone: member function 'read' is not defined in the class
int OutOfLine::read() const { return p_->value; }

// b: en mall.
template <typename T>
class Template {
 public:
  // rules: STN-106
  // expect: not-stone: its class is a template specialization or a local class
  Template() : p_(new T{1}) {}
  // rules: STN-106
  // expect: not-stone: its class is a template specialization or a local class
  ~Template() { delete p_; }
  Template(Template&&) = delete;
  // rules: STN-106
  // expect: not-stone: its class is a template specialization or a local class
  int read() const { return p_->value; }

 private:
  T* p_;
};
// rules: STN-106
// expect: not-stone: template specialization
int use_template() {
  Template<Resource> t;
  return t.read();
}

// c: en konstruktor initierar inte fältet (delete av ett skräpvärde).
class Uninitialized {
 public:
  // rules: STN-106
  // expect: not-stone: does not initialize 'p_'
  Uninitialized() {}
  // rules: STN-106
  // expect: not-stone: constructor 'Uninitialized::Uninitialized' does not initiali
  ~Uninitialized() { delete p_; }
  Uninitialized(Uninitialized&&) = delete;

 private:
  Resource* p_;
};

// c: tilldelning i konstruktorkroppen.
class AssignedInBody {
 public:
  // rules: STN-106
  // expect: not-stone: 'p_' is used in 'AssignedInBody::AssignedInBody' other than
  AssignedInBody() : p_(nullptr) { p_ = new Resource{1}; }
  // rules: STN-106
  // expect: not-stone: 'p_' is used in 'AssignedInBody::AssignedInBody' other than
  ~AssignedInBody() { delete p_; }
  AssignedInBody(AssignedInBody&&) = delete;

 private:
  Resource* p_;
};

// c: en array.
class ArrayNew {
 public:
  // rules: STN-106
  // expect: not-stone: initializes 'p_' with something other than new
  ArrayNew() : p_(new Resource[2]{}) {}
  // rules: STN-106
  // expect: not-stone: constructor 'ArrayNew::ArrayNew' initializes 'p_' with somet
  ~ArrayNew() { delete[] p_; }
  ArrayNew(ArrayNew&&) = delete;

 private:
  Resource* p_;
};

// c: en pekare utifrån (ägandet tas över).
class Adopts {
 public:
  // rules: STN-106
  // expect: not-stone: initializes 'p_' with something other than new
  explicit Adopts(Resource* r) : p_(r) {}
  // rules: STN-106
  // expect: not-stone: constructor 'Adopts::Adopts' initializes 'p_' with something
  ~Adopts() { delete p_; }
  Adopts(Adopts&&) = delete;

 private:
  Resource* p_;
};

// d: delete bara i en gren.
class ConditionalDelete {
 public:
  // rules: STN-106
  // expect: not-stone: other than by delete
  ConditionalDelete() : p_(new Resource{1}) {}
  // rules: STN-106
  // expect: not-stone: 'p_' is used in 'ConditionalDelete::~ConditionalDelete' othe
  ~ConditionalDelete() {
    if (p_) delete p_;
  }
  ConditionalDelete(ConditionalDelete&&) = delete;

 private:
  Resource* p_;
};

// d: två delete (dubbel frigöring).
class DoubleDelete {
 public:
  // rules: STN-106
  // expect: not-stone: once as a statement of its body
  DoubleDelete() : p_(new Resource{1}) {}
  // rules: STN-106
  // expect: not-stone: the destructor does not have 'delete p_;' once as a statemen
  ~DoubleDelete() {
    delete p_;
    delete p_;
  }
  DoubleDelete(DoubleDelete&&) = delete;

 private:
  Resource* p_;
};

// d: ingen delete.
class Leaks {
 public:
  // Utan delete är fältet observerande (STN-172); new utanför ett ägande
  // fält underkänns ändå.
  // rules: STN-106, STN-172
  // expect: not-stone: new-expression outside the initializer of an owning field (STN-106)
  Leaks() : p_(new Resource{1}) {}
  // rules: STN-172
  // expect: stone
  ~Leaks() {}
  Leaks(Leaks&&) = delete;

 private:
  Resource* p_;
};

// d: destruktorn läser efter delete.
class ReadAfterDelete {
 public:
  // rules: STN-106
  // expect: not-stone: other than by delete
  ReadAfterDelete() : p_(new Resource{1}), last_(0) {}
  // rules: STN-106
  // expect: not-stone: 'p_' is used in 'ReadAfterDelete::~ReadAfterDelete' other th
  ~ReadAfterDelete() {
    delete p_;
    last_ = p_->value;
  }
  ReadAfterDelete(ReadAfterDelete&&) = delete;

 private:
  Resource* p_;
  int last_;
};

// e: implicit kopiering (dubbel frigöring).
class Copyable {
 public:
  // rules: STN-106
  // expect: not-stone: its class is copyable
  Copyable() : p_(new Resource{1}) {}
  // rules: STN-106
  // expect: not-stone: its class is copyable (copy constructor
  ~Copyable() { delete p_; }

 private:
  Resource* p_;
};

// e: en defaulted flyttkonstruktor kopierar pekaren.
class DefaultedMove {
 public:
  // rules: STN-106
  // expect: not-stone: is not user-provided
  DefaultedMove() : p_(new Resource{1}) {}
  // rules: STN-106
  // expect: not-stone: member function 'DefaultedMove' is not user-provided
  ~DefaultedMove() { delete p_; }
  DefaultedMove(DefaultedMove&&) = default;

 private:
  Resource* p_;
};

// f: en metod byter objektet (reset-likt).
class Resets {
 public:
  // rules: STN-106
  // expect: not-stone: 'delete p_' outside the destructor
  Resets() : p_(new Resource{1}) {}
  // rules: STN-106
  // expect: not-stone: 'delete p_' outside the destructor, in 'Resets::reset'
  ~Resets() { delete p_; }
  Resets(Resets&&) = delete;
  // rules: STN-106
  // expect: not-stone: 'delete p_' outside the destructor, in 'Resets::reset'
  void reset(int v) {
    delete p_;
    p_ = new Resource{v};
  }

 private:
  Resource* p_;
};

// f: en metod lämnar ut pekaren.
class Leaks2 {
 public:
  // rules: STN-106
  // expect: not-stone: 'p_' is used in 'Leaks2::get' other than
  Leaks2() : p_(new Resource{1}) {}
  // rules: STN-106
  // expect: not-stone: 'p_' is used in 'Leaks2::get' other than as a test, a compar
  ~Leaks2() { delete p_; }
  Leaks2(Leaks2&&) = delete;
  // rules: STN-106
  // expect: not-stone: 'p_' is used in 'Leaks2::get' other than as a test, a compar
  Resource* get() const { return p_; }

 private:
  Resource* p_;
};

// f: en const-metod ändrar det ägda.
class ConstWrites {
 public:
  // rules: STN-106
  // expect: not-stone: is const but may change what 'p_' owns
  ConstWrites() : p_(new Resource{1}) {}
  // rules: STN-106
  // expect: not-stone: 'ConstWrites::poke' is const but may change what 'p_' owns
  ~ConstWrites() { delete p_; }
  ConstWrites(ConstWrites&&) = delete;
  // rules: STN-106
  // expect: not-stone: 'ConstWrites::poke' is const but may change what 'p_' owns
  void poke() const { p_->value = 2; }

 private:
  Resource* p_;
};

// f: en const-metod lämnar ut resultatet av en const-metod på det ägda, en
// referens in i det.
struct Cell {
  int v;
  // rules: STN-106
  // expect: stone
  const int& ref() const { return v; }
};

class LeaksCall {
 public:
  // rules: STN-106
  // expect: not-stone: 'LeaksCall::get' returns a reference into what 'p_' owns, which an owning field does not allow
  LeaksCall() : p_(new Cell{1}) {}
  // rules: STN-106
  // expect: not-stone: 'LeaksCall::get' returns a reference into what 'p_' owns, which an owning field does not allow
  ~LeaksCall() { delete p_; }
  LeaksCall(LeaksCall&&) = delete;
  // rules: STN-106
  // expect: not-stone: 'LeaksCall::get' returns a reference into what 'p_' owns, which an owning field does not allow
  const int& get() const { return p_->ref(); }

 private:
  Cell* p_;
};

// f: ett annat objekts fält.
class Other {
 public:
  // rules: STN-106
  // expect: not-stone: 'p_' is used in 'Other::same' other than
  Other() : p_(new Resource{1}) {}
  // rules: STN-106
  // expect: not-stone: 'p_' is used in 'Other::same' other than as a test, a compar
  ~Other() { delete p_; }
  Other(Other&&) = delete;
  // rules: STN-106
  // expect: not-stone: 'p_' is used in 'Other::same' other than as a test, a compar
  bool same(const Other& o) const { return p_ == o.p_; }

 private:
  Resource* p_;
};

// f: i en lambda.
class InLambda {
 public:
  // rules: STN-106
  // expect: not-stone: is used in a lambda
  InLambda() : p_(new Resource{1}) {}
  // rules: STN-106
  // expect: not-stone: 'p_' is used in a lambda in 'InLambda::read'
  ~InLambda() { delete p_; }
  InLambda(InLambda&&) = delete;
  // rules: STN-106
  // expect: not-stone: 'p_' is used in a lambda in 'InLambda::read'
  int read() const {
    auto f = [this] { return p_->value; };
    return f();
  }

 private:
  Resource* p_;
};

// new utan initierare: fälten är oinitierade.
class NoInit {
 public:
  // rules: STN-106
  // expect: not-stone: fields not initialized
  NoInit() : p_(new Resource) {}
  // rules: STN-106
  // expect: stone: assuming
  ~NoInit() { delete p_; }
  NoInit(NoInit&&) = delete;
  // rules: STN-106
  // expect: stone: requires non-empty 'this->p_'
  int read() const { return p_->value; }

 private:
  Resource* p_;
};

// STN-89: avreferering på grenen där fältet är null.
class WrongBranch {
 public:
  // rules: STN-106
  // expect: stone: assuming
  WrongBranch() : p_(new Resource{1}) {}
  // rules: STN-106
  // expect: stone: assuming
  ~WrongBranch() { delete p_; }
  WrongBranch(WrongBranch&&) = delete;
  // rules: STN-106, STN-89
  // expect: not-stone: dereferences '*this.p_', which may be empty
  int read() const {
    if (!p_) return p_->value;
    return 0;
  }

 private:
  Resource* p_;
};

// STN-89: konstruktorkroppen avrefererar ett fält som initierades med nullptr.
class NullInBody {
 public:
  // rules: STN-106, STN-89
  // expect: not-stone: dereferences '*this.p_', which may be empty
  explicit NullInBody(int v) : p_(nullptr) { p_->value = v; }
  // rules: STN-106
  // expect: stone: assuming
  ~NullInBody() { delete p_; }
  NullInBody(NullInBody&&) = delete;

 private:
  Resource* p_;
};

// new och delete utanför ett ägande fält.
// rules: STN-106
// expect: not-stone: new-expression outside the initializer of an owning field
int local_new() {
  Resource* r = new Resource{1};
  int v = r->value;
  delete r;
  return v;
}

// Avreferering av ett fält som kan vara null (en konstruktor ger nullptr).
// rules: STN-106, STN-89
// expect: not-stone: which may be empty
int empty_unchecked() {
  Owner o;
  return o.unchecked();
}

// Flyttilldelning med vakt mot självflytt (x = std::move(x) från vilken anropare som helst).
class Movable {
 public:
  // rules: STN-106
  // expect: stone: assuming
  explicit Movable(int value) : resource_(new Resource{value}) {}
  // rules: STN-106
  // expect: stone: assuming
  ~Movable() { delete resource_; }
  Movable(const Movable&) = delete;
  Movable& operator=(const Movable&) = delete;
  // rules: STN-106
  // expect: stone: assuming
  Movable(Movable&& other) noexcept : resource_(std::exchange(other.resource_, nullptr)) {}
  // rules: STN-106
  // expect: stone: assuming
  Movable& operator=(Movable&& other) noexcept {
    if (this != &other) {
      delete resource_;
      resource_ = std::exchange(other.resource_, nullptr);
    }
    return *this;
  }
  // rules: STN-106
  // expect: stone
  int read() const { return resource_ ? resource_->value : 0; }
  // rules: STN-106
  // expect: stone: requires non-empty 'this->resource_'
  int unchecked() const { return resource_->value; }

 private:
  Resource* resource_;
};

// rules: STN-106
// expect: stone: assuming
int move_assign(int initial, int replacement) {
  Movable destination{initial};
  Movable source{replacement};
  destination = std::move(source);
  return destination.read();
}

// Utan vakt: x = std::move(x) tar bort objektet och behåller pekaren (dubbel delete).
class NoGuard {
 public:
  // rules: STN-106
  // expect: not-stone: the move assignment operator is not
  NoGuard() : p_(new Resource{1}) {}
  // rules: STN-106
  // expect: not-stone: the move assignment operator is not
  ~NoGuard() { delete p_; }
  // rules: STN-106
  // expect: not-stone: the move assignment operator is not
  NoGuard& operator=(NoGuard&& o) noexcept {
    delete p_;
    p_ = std::exchange(o.p_, nullptr);
    return *this;
  }

 private:
  Resource* p_;
};

// Fel ordning: o.p_ tas innan det gamla tas bort, sedan tas det nya bort.
class WrongOrder {
 public:
  // rules: STN-106
  // expect: not-stone: the move assignment operator is not
  WrongOrder() : p_(new Resource{1}) {}
  // rules: STN-106
  // expect: not-stone: the move assignment operator is not
  ~WrongOrder() { delete p_; }
  // rules: STN-106
  // expect: not-stone: the move assignment operator is not
  WrongOrder& operator=(WrongOrder&& o) noexcept {
    if (this != &o) {
      p_ = std::exchange(o.p_, nullptr);
      delete p_;
    }
    return *this;
  }

 private:
  Resource* p_;
};

// En annan form av vakten (tidig retur): sund, men inte formen.
class EarlyReturn {
 public:
  // rules: STN-106
  // expect: not-stone: the move assignment operator is not
  EarlyReturn() : p_(new Resource{1}) {}
  // rules: STN-106
  // expect: not-stone: the move assignment operator is not
  ~EarlyReturn() { delete p_; }
  // rules: STN-106
  // expect: not-stone: the move assignment operator is not
  EarlyReturn& operator=(EarlyReturn&& o) noexcept {
    if (this == &o) return *this;
    delete p_;
    p_ = std::exchange(o.p_, nullptr);
    return *this;
  }

 private:
  Resource* p_;
};

// Nytt objekt i tilldelningen: `new` kan kasta efter delete (p_ dinglar).
class ReplacesWithNew {
 public:
  // rules: STN-106
  // expect: not-stone: the move assignment operator is not
  ReplacesWithNew() : p_(new Resource{1}) {}
  // rules: STN-106
  // expect: not-stone: the move assignment operator is not
  ~ReplacesWithNew() { delete p_; }
  // rules: STN-106
  // expect: not-stone: the move assignment operator is not
  ReplacesWithNew& operator=(ReplacesWithNew&& o) noexcept {
    if (this != &o) {
      delete p_;
      p_ = new Resource{o.p_ ? o.p_->value : 0};
    }
    return *this;
  }

 private:
  Resource* p_;
};

// Avreferering mellan delete och tilldelning (dinglande).
class UseBetween {
 public:
  // rules: STN-106
  // expect: not-stone: the move assignment operator is not
  UseBetween() : p_(new Resource{1}), last_(0) {}
  // rules: STN-106
  // expect: not-stone: the move assignment operator is not
  ~UseBetween() { delete p_; }
  // rules: STN-106
  // expect: not-stone: the move assignment operator is not
  UseBetween& operator=(UseBetween&& o) noexcept {
    if (this != &o) {
      delete p_;
      last_ = p_->value;
      p_ = std::exchange(o.p_, nullptr);
    }
    return *this;
  }

 private:
  Resource* p_;
  int last_;
};

// Efter en egen konstruktor är bara de delar tomma som konstruktorns
// sammanfattning lämnar tomma (STN-89): ett Movable ur Movable(int) är fullt,
// också i en vektor.
// rules: STN-106, STN-89
// expect: stone: assuming
int movable_in_vector(int a, int b) {
  std::vector<Movable> w;
  w.push_back(Movable{a});
  w.emplace_back(b);
  return w[0].unchecked() + w[1].unchecked();
}

// An element that std builds from arguments has the state that the
// constructors std runs leave (UserCodeScan): emplace_back(a) runs only
// Owner(int), which fills the field; Owner(), which leaves it empty, is not run.
// rules: STN-106, STN-89
// expect: stone: assuming
int owner_in_vector_unchecked(int a) {
  std::vector<Owner> w;
  w.emplace_back(a);
  return w[0].unchecked();
}

// emplace_back() runs Owner(): the element may be empty.
// rules: STN-106, STN-89
// expect: not-stone: which assumes it is not
int owner_in_vector_default() {
  std::vector<Owner> w;
  w.emplace_back();
  return w[0].unchecked();
}

// Other user code in between (a conversion function that makes the
// element): any constructor may have built it.
struct OwnerMaker {
  int value;
  // rules: STN-106
  // expect: stone: assuming
  explicit operator Owner() const { return Owner{}; }
};

// rules: STN-106, STN-89
// expect: not-stone: which assumes it is not
int owner_in_vector_converted(const OwnerMaker& m) {
  std::vector<Owner> w;
  w.emplace_back(m);
  return w[0].unchecked();
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"Owner::Owner@18", [] { Owner o{3}; return o.read() == 3 ? 0 : 1; }},
    {"Owner::Owner@21", [] { Owner o; return o.read() == 0 && o.empty() ? 0 : 1; }},
    {"Owner::~Owner", [] { { Owner o{3}; } return 0; }},
    {"Owner::Owner@29", [] { Owner a{2}; Owner b{std::move(a)}; return !a.has_resource() && b.read() == 2 ? 0 : 1; }},
    {"Owner::has_resource", [] { Owner o{1}; Owner e; return o.has_resource() && !e.has_resource() ? 0 : 1; }},
    {"Owner::read", [] { Owner o{4}; Owner e; return o.read() == 4 && e.read() == 0 ? 0 : 1; }},
    {"Owner::write", [] { Owner o{4}; o.write(6); Owner e; e.write(1); return o.read() == 6 ? 0 : 1; }},
    {"Owner::unchecked", [] { Owner o{5}; return o.unchecked() == 5 ? 0 : 1; }},
    {"Owner::bump", [] { Owner o{5}; o.bump(); return o.read() == 6 ? 0 : 1; }},
    {"Owner::empty", [] { Owner o{5}; return o.empty() ? 1 : 0; }},
    {"read_through_reference", [] { Owner o{7}; return read_through_reference(o) == 7 ? 0 : 1; }},
    {"write_through_reference", [] { Owner o{7}; write_through_reference(o, 8); return o.read() == 8 ? 0 : 1; }},
    {"scoped_owner", [] { return scoped_owner(1, 2) == 2 ? 0 : 1; }},
    {"move_construct_owner", [] { return move_construct_owner(3) == 3 ? 0 : 1; }},
    {"unchecked_parameter", [] { Owner o{9}; return unchecked_parameter(o) == 9 ? 0 : 1; }},
    {"in_vector", [] { return in_vector(3) == 3 ? 0 : 1; }},
    {"Pair::Pair", [] { Pair p{1}; return p.sum() == 1 ? 0 : 1; }},
    {"Pair::~Pair", [] { { Pair p{1}; } return 0; }},
    {"Pair::sum", [] { Pair p{2}; return p.sum() == 2 ? 0 : 1; }},
    {"WrongBranch::WrongBranch", [] { WrongBranch w; return 0; }},
    {"WrongBranch::~WrongBranch", [] { { WrongBranch w; } return 0; }},
    {"NullInBody::~NullInBody", [] { return 0; }},
    {"pair_sum", [] { return pair_sum(4) == 4 ? 0 : 1; }},
    {"Calls::Calls", [] { Calls c{1, 2}; return c.total() == 3 ? 0 : 1; }},
    {"Calls::~Calls", [] { { Calls c{1, 2}; } return 0; }},
    {"Calls::total", [] { Calls c{1, 2}; return c.total() == 3 ? 0 : 1; }},
    {"Calls::total_deref", [] { Calls c{1, 2}; return c.total_deref() == 3 ? 0 : 1; }},
    {"Calls::unchecked", [] { Calls c{1, 2}; return c.unchecked() == 3 ? 0 : 1; }},
    {"Calls::reset", [] { Calls c{1, 2}; c.reset(); return c.total() == 0 ? 0 : 1; }},
    {"calls_total", [] { return calls_total(1, 2) == 6 ? 0 : 1; }},
    {"Bag::grow", [] { Bag b; b.grow(); return b.v.size() == 1 ? 0 : 1; }},
    {"OwnsBag::OwnsBag", [] { OwnsBag o; return o.set_first(1) == 0 ? 0 : 1; }},
    {"OwnsBag::~OwnsBag", [] { { OwnsBag o; o.push(1); } return 0; }},
    {"OwnsBag::push", [] { OwnsBag o; o.push(4); return o.set_first(5) == 5 ? 0 : 1; }},
    {"OwnsBag::set_first", [] { OwnsBag o; o.push(1); return o.set_first(7) == 7 ? 0 : 1; }},
    {"OwnsBag::pass", [] { OwnsBag o; o.pass(3); return o.set_first(3) == 3 ? 0 : 1; }},
    {"with_bag", [] { Bag b; with_bag(b, 2); return b.v.size() == 1 ? 0 : 1; }},
    {"Movable::Movable@698", [] { Movable m{1}; return m.read() == 1 ? 0 : 1; }},
    {"Movable::~Movable", [] { { Movable m{1}; } return 0; }},
    {"Movable::Movable@706", [] { Movable a{2}; Movable b{std::move(a)}; return b.read() == 2 && a.read() == 0 ? 0 : 1; }},
    {"Movable::operator=", [] {
       Movable a{1}, b{2};
       a = std::move(b);
       Movable* self = &a;
       a = std::move(*self);  // självflytt av ett fullt objekt
       std::vector<Movable> v;
       v.emplace_back(3);
       std::swap(v[0], v[0]);
       return a.read() == 2 && v[0].read() == 3 ? 0 : 1; }},
    {"Movable::read", [] { Movable m{4}; return m.read() == 4 ? 0 : 1; }},
    {"Movable::unchecked", [] { Movable m{4}; return m.unchecked() == 4 ? 0 : 1; }},
    {"move_assign", [] { return move_assign(1, 2) == 2 ? 0 : 1; }},
    {"movable_in_vector", [] { return movable_in_vector(1, 2) == 3 ? 0 : 1; }})
#endif
