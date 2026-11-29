// Observerande pekarparametrar (STN-112): T* och const T* till en värde- eller
// objekttyp. Lånemodellen följer lånen som för en referens och null som för en
// lokal pekare (STN-89). En okontrollerad avreferering blir ett krav som syns
// i domen, och anroparna kontrolleras mot det.

#include <pork/annotations.hpp>

#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <new>
#include <variant>

struct Node {
  int value;
};

// rules: STN-112
// expect: stone: requires non-null 'n'
int read(const Node* n) { return n->value; }

// Kontrollerad först: inget krav, null är tillåtet.
// rules: STN-112
// expect: stone
int value_or_zero(const Node* n) {
  if (n == nullptr) return 0;
  return n->value;
}

// rules: STN-112, STN-89
// expect: stone
int by_address(Node& a) { return read(&a); }

// rules: STN-112
// expect: not-stone: loans: passes nullptr, which may be null, to 'read', which dereferences it
int by_null() { return read(nullptr); }

// Kravet förs vidare till anroparens parameter.
// rules: STN-112
// expect: stone: requires non-null 'maybe'
int by_parameter(const Node* maybe) { return read(maybe); }

// rules: STN-112, STN-89
// expect: stone
int by_checked(const Node* maybe) {
  if (maybe) return read(maybe);
  return 0;
}

// rules: STN-112, STN-89
// expect: not-stone: loans: passes 'p', which may be null, to 'read', which dereferences it
int by_maybe_null_local(Node& a, bool use) {
  const Node* p = use ? &a : nullptr;
  return read(p);
}

// rules: STN-112
// expect: stone: requires non-null 'p'
int read_int(const int* p) { return *p; }

// std::get_if kan ge null.
// rules: STN-112, STN-89
// expect: not-stone: loans: passes the argument, which may be null, to 'read_int', which dereferences it
int by_get_if(const std::variant<int, float>& v) { return read_int(std::get_if<int>(&v)); }

// rules: STN-112, STN-89
// expect: stone: assuming
int by_checked_get_if(const std::variant<int, float>& v) {
  const int* p = std::get_if<int>(&v);
  return p != nullptr ? read_int(p) : 0;
}

// Skrivning genom en pekare och aliasregeln (G3), som med referenser.
// rules: STN-112
// expect: stone: requires non-null 'dst', 'src'
void copy(Node* dst, const Node* src) { dst->value = src->value; }

// rules: STN-112, STN-62
// expect: not-stone: loans: operands 'a' and 'a' of the call to 'copy' may be the same object and one is changed
void copy_to_itself(Node& a) { copy(&a, &a); }

// rules: STN-112, STN-62
// expect: not-stone: loans: operands 'a' and 'a' of the call to 'copy' may be the same object and one is changed
void copy_to_itself_via_locals(Node& a) {
  Node* p = &a;
  const Node* q = &a;
  copy(p, q);
}

// rules: STN-112
// expect: stone: requires non-null 'src'
void copy_into(Node& dst, const Node* src) { dst.value = src->value; }

// En referens och en pekare till samma objekt.
// rules: STN-112, STN-62
// expect: not-stone: loans: operands 'a' and 'a' of the call to 'copy_into' may be the same object and one is changed
void copy_into_itself(Node& a) { copy_into(a, &a); }

// Två läsande pekare till samma objekt är tillåtna.
// rules: STN-112
// expect: stone: requires non-null 'x', 'y'
int sum2(const Node* x, const Node* y) { return x->value + y->value; }

// rules: STN-112
// expect: stone
int sum_with_itself(const Node& a) { return sum2(&a, &a); }

// rules: STN-112
// expect: stone
int sum_distinct(const Node& a, const Node& b) { return sum2(&a, &b); }

// Ompekning: kravet gäller källan.
// rules: STN-112
// expect: stone: requires non-null 'b'
int repoint(const Node* a, const Node* b) {
  a = b;
  return a->value;
}

// Ompekning till något som kan vara null.
// rules: STN-112, STN-89
// expect: not-stone: loans: dereferences 'a', which may be null
int repoint_null(const Node* a) {
  a = nullptr;
  return a->value;
}

// Egen kod utan sammanfattning antas avreferera varje pekarargument.
PORK_TRUSTED int external(const Node* n);

// rules: STN-112, STN-24
// expect: stone: assuming external
int to_external(Node& a) { return external(&a); }

// rules: STN-112, STN-24
// expect: stone: assuming external; requires non-null 'maybe'
int to_external_unchecked(const Node* maybe) { return external(maybe); }

// rules: STN-112, STN-24
// expect: not-stone: loans: passes nullptr, which may be null, to 'external', which dereferences it
int to_external_null() { return external(nullptr); }

// Inte observerande pekare.
// rules: STN-12
// expect: not-stone: parameter 'p' has type void *
int void_pointer(void* p) { return p != nullptr; }

// rules: STN-12
// expect: not-stone: parameter 'p' has type Node **
int pointer_to_pointer(Node** p) { return p != nullptr; }

struct Shape {
  virtual ~Shape() = default;
  virtual int area() const = 0;
};

// rules: STN-112
// expect: not-stone: parameter 's' has type const Shape * (pointer to a polymorphic type)
int polymorphic(const Shape* s) { return s != nullptr; }

// Aritmetik, index och delete stannar utanför (STN-39).
// rules: STN-112, STN-39
// expect: not-stone
int second(const int* p) { return p[1]; }

// rules: STN-112, STN-39
// expect: not-stone: pointer arithmetic or ordering: +
int next_value(const int* p) { return *(p + 1); }

// rules: STN-112, STN-62
// expect: not-stone: delete-expression outside the destructor of an owning field (STN-106)
void drop(Node* p) { delete p; }

// Null i andra pekaruttryck än variabler (från testsamlingen).
// rules: STN-112, STN-89
// expect: not-stone: loans: dereferences a pointer, which may be null
int dereference_choice(Node& a, bool clear) { return *(clear ? static_cast<const int*>(nullptr) : &a.value); }

// rules: STN-112, STN-89
// expect: not-stone: loans: dereferences a pointer, which may be null
int reversed_guard(const Node* n) { return (n ? static_cast<const Node*>(nullptr) : n)->value; }

// Vilken av p och q som blir null är okänt.
// rules: STN-112, STN-89
// expect: not-stone: loans: dereferences 'p', which may be null
int selected_slot(Node& a, bool clear) {
  const Node* p = &a;
  const Node* q = &a;
  (clear ? p : q) = nullptr;
  return p->value;
}

// rules: STN-112, STN-11
// expect: stone
const Node* maybe_node(const Node* n, bool clear) {
  if (clear) return nullptr;
  return n;
}

// rules: STN-112, STN-89
// expect: not-stone: loans: dereferences a pointer, which may be null
int chained(Node& a) { return maybe_node(&a, true)->value; }

// Fria std-funktioner som returnerar sitt argument: null följer med (från
// testsamlingen, false_stone_pointer_passthrough).
// rules: STN-112, STN-89
// expect: not-stone: loans: dereferences a pointer, which may be null
int to_address_null(const Node* n) {
  if (n) return 0;
  return std::to_address(n)->value;
}

// rules: STN-112, STN-89
// expect: not-stone: loans: dereferences a pointer, which may be null
int launder_null(const Node* n) {
  if (n) return 0;
  return std::launder(n)->value;
}

// rules: STN-112
// expect: stone: assuming std::to_address
int to_address_of(Node& a) { return std::to_address(&a)->value; }

// Kravet följer med genom to_address.
// rules: STN-112
// expect: stone: assuming std::to_address; requires non-null 'n'
int to_address_param(const Node* n) { return std::to_address(n)->value; }

// Std-medlemmar (från testsamlingen, false_stone_std_member_null).
// get() kopierad till en lokal ger samma krav som u.get()->value.
// rules: STN-112, STN-89
// expect: stone: assuming std::unique_ptr::get, type std::unique_ptr; requires non-empty 'u'
int copied_get(const std::unique_ptr<Node>& u) {
  const Node* p = u.get();
  return p->value;
}

// rules: STN-112, STN-89
// expect: not-stone: loans: passes 'empty', which may be empty, to 'copied_get', which assumes it is not
int copied_get_empty() {
  const std::unique_ptr<Node> empty;
  return copied_get(empty);
}

// En statisk medlemsfunktion är en fri funktion: find ger null när tecknet saknas.
// rules: STN-112, STN-89
// expect: not-stone: loans: dereferences 'p', which may be null
int traits_find_missing() {
  const char* p = std::char_traits<char>::find("abc", 3, 'x');
  return *p;
}

// rules: STN-112, STN-89
// expect: stone: assuming std::char_traits::find
int traits_find_checked() {
  const char* p = std::char_traits<char>::find("abc", 3, 'b');
  return p ? *p : 0;
}

// data() på en tom vy eller span är nullptr.
// rules: STN-112, STN-89
// expect: not-stone: loans: dereferences a pointer, which may be null
int empty_view() {
  const std::string_view sv;
  return *sv.data();
}

// rules: STN-112, STN-89
// expect: not-stone: loans: dereferences 'p', which may be null
int empty_span() {
  const std::span<const int> s;
  const int* p = s.data();
  return *p;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
int external(const Node* n) { return n->value; }
PORK_RUN_CASES(
    {"dereference_choice", [] { Node a{1}; return dereference_choice(a, true); }},
    {"reversed_guard", [] { Node a{1}; return reversed_guard(&a); }},
    {"selected_slot", [] { Node a{1}; return selected_slot(a, true); }},
    {"chained", [] { Node a{1}; return chained(a); }},
    {"to_address_null", [] { return to_address_null(nullptr); }},
    {"launder_null", [] { return launder_null(nullptr); }},
    {"to_address_of", [] { Node a{0}; return to_address_of(a); }},
    {"to_address_param", [] { Node a{0}; return to_address_param(&a); }},
    {"copied_get_empty", [] { return copied_get_empty(); }},
    {"traits_find_missing", [] { return traits_find_missing(); }},
    {"traits_find_checked", [] { return traits_find_checked() == 'b' ? 0 : 1; }},
    {"empty_view", [] { return empty_view(); }},
    {"empty_span", [] { return empty_span(); }})
#endif
