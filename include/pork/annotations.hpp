#pragma once

// Annotations for pork. Include this in the code to be analysed. Every
// annotation is described in docs/reference.md.
//
//   PORK_STONE int f(int a);    // f must be Stone (otherwise an error, exit 1)
//   PORK_TRUSTED int g(int a);  // g counts as Stone without analysis; callers
//                               // get "stone: assuming g"
//   PORK_NO_ALLOC int h(int a); // h and its callees must allocate nothing
//                               // (otherwise an error, exit 1, STN-272)
//   PORK_TRUSTED PORK_EFFECT(self) int send(std::string_view text);
//                               // a member of a class with a trusted field:
//                               // changes only *this, reads its arguments,
//                               // keeps no loan (STN-258); the callers'
//                               // verdicts show it. A wrong word is a wrong
//                               // Stone verdict for every caller.
//
//   int half(int a) {
//     PORK_PRE(a >= 0);                    // precondition (as SPARK Pre)
//     PORK_POST(int r, r >= 0 && r <= a);  // postcondition (as SPARK Post)
//     return a / 2;
//   }
//
//   void bump(int& x) {
//     PORK_PRE(x < 100);
//     PORK_POST(void, x <= 100);           // void function: no result
//     x = x + 1;
//   }
//
// The contracts stand first in the body. In PORK_POST, a parameter taken by
// value or const& is its value on entry, a T& parameter its value on exit.
//
//   void tire(Team& t) {
//     PORK_UNCHANGED(t.stamina.size());    // the same value at return as on entry
//     ...
//   }
//
// PORK_UNCHANGED(e) (an integer, bool or enum) says what PORK_POST cannot say
// about a T& parameter: that e does not change. Silver proves it at every
// return, and after the call a caller knows that e has the same value as
// before.
//
//   void record(Path& p, Vec2 v) {
//     PORK_POST(void, p.size() <= PORK_OLD(p.size()) + 1);  // grew by at most one
//     ...
//   }
//
// PORK_OLD(e) (an integer, bool or enum, only inside PORK_POST) is the value
// of e on entry. PORK_UNCHANGED(e) means PORK_POST(void, e == PORK_OLD(e)).
//
// The contracts compile to nothing in an ordinary build (the conditions are
// type-checked but never run). When pork analyses the code (PORK_ANALYSIS
// is defined) they become calls of pork::pre, pork::post and so on. Silver
// assumes the precondition in the function and proves the postcondition; a
// caller checks the precondition and then uses only the postcondition (the
// function's code is not included: a modular proof).
//
//   int invoice(int price, bool discount, int& audit) {
//     PORK_DEPENDS(audit, price);            // audit may depend only on price
//     PORK_DEPENDS_RESULT(price, discount);  // what the result may depend on
//     ...
//   }
//
// PORK_DEPENDS (Bronze, spec/3_bronze.txt) lists what an output may depend
// on; pork checks it against the derived data flow. It uses __VA_OPT__, so
// the analysed code must be C++20 or later.
//
// A type invariant (as SPARK Type_Invariant), in a struct:
//
//   struct Range {
//     int lo, hi;
//     PORK_INVARIANT(lo <= hi);
//   };
//
// It becomes the method `bool pork_invariant() const`, which can also be
// called (in tests, for example). Silver adds it at function boundaries, by
// type: for a parameter of the type (value, const& or &) and for *this it is
// a precondition; for a T& parameter, *this in a non-const method and a
// result of the type it is also a postcondition. Functions that the
// invariant itself calls (transitively) are exempt. Inside a function the
// invariant may be broken for a while.
//
// Contracts for an interface (as SPARK's Pre'Class/Post'Class) stand in a
// contract file of their own, a C++ file analysed together with the others.
// Per method, a free function with the same name, the interface as the first
// parameter (const I& for a const method, otherwise I&) and then the
// method's parameters, with only PORK_PRE/PORK_POST in the body:
//
//   #pragma clang diagnostic ignored "-Wreturn-type"
//   PORK_INTERFACE_CONTRACT int now(const IClock& self) { PORK_POST(int r, r >= 0); }
//
// A dispatching call checks the precondition and uses the postcondition;
// every known implementation is proved to meet the contract.
//
// A queue port (STN-207) is an interface whose implementation passes the
// messages on to another thread or process, as a message queue does:
//
//   class PORK_QUEUE IDataOut {
//    public:
//     virtual ~IDataOut() = default;
//     virtual void publish(std::string_view data) = 0;
//   };
//
// What goes through it is a value, a view the implementation copies before
// it returns, a std::unique_ptr moved in or a std::shared_ptr<const T>.
//
// Compilers other than clang see empty attribute macros.

// Clang can drop an attribute on a declaration after the definition.
// Make that an analysis error, scoped to this attribute alone.
#if defined(PORK_ANALYSIS)
#define PORK_DETAIL_ANNOTATE(...)                                  \
  _Pragma("clang diagnostic push")                                 \
  _Pragma("clang diagnostic error \"-Wignored-attributes\"")         \
  [[clang::annotate(__VA_ARGS__)]] _Pragma("clang diagnostic pop")
#define PORK_EQUIVALENT(...) PORK_DETAIL_ANNOTATE("pork::equivalent", __VA_ARGS__)
#else
#define PORK_DETAIL_ANNOTATE(...) [[clang::annotate(__VA_ARGS__)]]
#define PORK_EQUIVALENT(...)
#endif

#if defined(__clang__)
#define PORK_STONE PORK_DETAIL_ANNOTATE("pork::stone")
#define PORK_TRUSTED PORK_DETAIL_ANNOTATE("pork::trusted")
#define PORK_INTERFACE_CONTRACT PORK_DETAIL_ANNOTATE("pork::interface_contract")
#define PORK_QUEUE PORK_DETAIL_ANNOTATE("pork::queue")
#define PORK_EFFECT(word) PORK_DETAIL_ANNOTATE("pork::effect", #word)
#define PORK_NO_ALLOC PORK_DETAIL_ANNOTATE("pork::no_alloc")
#else
#define PORK_STONE
#define PORK_TRUSTED
#define PORK_INTERFACE_CONTRACT
#define PORK_QUEUE
#define PORK_EFFECT(word)
#define PORK_NO_ALLOC
#endif

// PORK_POST(T r, cond) becomes a lambda with the parameter r. When the
// condition does not use r, -Wunused-parameter shall not warn in the macro.
// clang: a pragma around the lambda (clang warns about [[maybe_unused]] on a
// void parameter, PORK_POST(void, ...)); gcc and others: [[maybe_unused]] on
// the parameter. Other parameters are warned about as usual.
#if defined(__clang__)
#define PORK_DETAIL_POST_LAMBDA(result, ...)                                                       \
  _Pragma("clang diagnostic push") _Pragma("clang diagnostic ignored \"-Wunused-parameter\"")    \
      [&](result) -> bool { return (__VA_ARGS__); } _Pragma("clang diagnostic pop")
#else
#define PORK_DETAIL_POST_LAMBDA(result, ...) [&]([[maybe_unused]] result) -> bool { return (__VA_ARGS__); }
#endif

#if defined(PORK_ANALYSIS)
namespace pork {
// SLV-244: the guard permits an exceptional exit. It is not a precondition.
// Stone checks the declaration. Silver does not yet prove declared exits.
template <typename E>
[[clang::annotate("pork::throws_if")]] constexpr void throws_if(bool) noexcept {}
[[clang::annotate("pork::pre")]] constexpr void pre(bool) noexcept {}
[[clang::annotate("pork::proved_for")]] constexpr void proved_for(decltype(sizeof(0))) noexcept {}
[[clang::annotate("pork::proof_value")]] int proof_value(bool);
template <typename F>
[[clang::annotate("pork::post")]] constexpr void post(const F&) noexcept {}
template <typename T>
[[clang::annotate("pork::unchanged")]] constexpr void unchanged(const T&) noexcept {}
template <typename T>
[[clang::annotate("pork::old")]] constexpr T old(const T& v) noexcept { return v; }
template <typename... T>
[[clang::annotate("pork::depends")]] constexpr void depends(const T&...) noexcept {}
template <typename... T>
[[clang::annotate("pork::depends_result")]] constexpr void depends_result(const T&...) noexcept {}
[[clang::annotate("pork::loop_invariant")]] constexpr void loop_invariant(bool) noexcept {}
template <typename T>
[[clang::annotate("pork::active")]] constexpr bool active(const T&) noexcept { return true; }
}  // namespace pork
#define PORK_THROWS_IF(E, ...) ::pork::throws_if<E>(__VA_ARGS__)
#define PORK_PRE(...) ::pork::pre(__VA_ARGS__)
// Only a fallback proof domain. It never restricts an ordinary call.
// Keep the operand unevaluated in the analysis CFG as in the runtime header.
#define PORK_PROVED_FOR(...) ::pork::proved_for(sizeof(::pork::proof_value(__VA_ARGS__)))
// Bronze (spec/3_bronze.txt): the output may depend only on the allowed places.
#define PORK_DEPENDS(output, ...) ::pork::depends(output __VA_OPT__(, ) __VA_ARGS__)
#define PORK_DEPENDS_RESULT(...) ::pork::depends_result(__VA_ARGS__)
#define PORK_POST(result, ...) ::pork::post(PORK_DETAIL_POST_LAMBDA(result, __VA_ARGS__))
#define PORK_UNCHANGED(...) ::pork::unchanged(__VA_ARGS__)
#define PORK_OLD(...) ::pork::old(__VA_ARGS__)
// Silver (SLV-125): the first statement of a loop body; holds at the start of
// every round. Checked, never assumed without proof.
#define PORK_LOOP_INVARIANT(...) ::pork::loop_invariant(__VA_ARGS__)
// Silver (SLV-254): m is the active member of the scalar union u; reads no value.
#define PORK_ACTIVE(...) ::pork::active(__VA_ARGS__)
#define PORK_INVARIANT(...)                                                              \
  [[clang::annotate("pork::invariant")]] bool pork_invariant() const { return (__VA_ARGS__); } \
  static_assert(true)
#else
#include <type_traits>
// The condition converts to bool implicitly, as in the analysis (and as a
// PORK_POST's): an explicit operator bool needs static_cast<bool> in both.
#define PORK_PROVED_FOR(...) PORK_PRE(__VA_ARGS__)
#define PORK_THROWS_IF(E, ...) static_cast<void>(sizeof(::pork::detail::throws_if<E>(__VA_ARGS__)))
#define PORK_PRE(...) static_cast<void>(sizeof(::pork::detail::pre(__VA_ARGS__)))
namespace pork::detail {
template <typename E>
int throws_if(bool);  // only inside sizeof
int pre(bool);  // only inside sizeof
// A condition that does not convert to bool implicitly (an explicit
// operator bool: std::optional, std::unique_ptr, std::function) is a
// compile error; this overload gives it a message that says what to write.
template <typename T>
inline constexpr bool pre_converts_to_bool = false;
template <typename T>
struct pre_condition {
  static_assert(pre_converts_to_bool<T>,
                "PORK_PRE: the condition must convert to bool implicitly, as in the analysis; for a type with an "
                "explicit operator bool write what it means: x.has_value(), x != nullptr, or static_cast<bool>(x)");
  using type = int;
};
template <typename T>
  requires(!std::is_convertible_v<T, bool>)
typename pre_condition<T>::type pre(T&&);  // only inside sizeof
template <typename... T>
int names(const T&...);  // only inside sizeof: the compiler checks the names, no code
}  // namespace pork::detail
#define PORK_DEPENDS(output, ...) static_cast<void>(sizeof(::pork::detail::names(output __VA_OPT__(, ) __VA_ARGS__)))
#define PORK_DEPENDS_RESULT(...) static_cast<void>(sizeof(::pork::detail::names(__VA_ARGS__)))
#define PORK_POST(result, ...) static_cast<void>(PORK_DETAIL_POST_LAMBDA(result, __VA_ARGS__))
#define PORK_UNCHANGED(...) static_cast<void>(sizeof(__VA_ARGS__))
#define PORK_OLD(...) (__VA_ARGS__)
#define PORK_LOOP_INVARIANT(...) static_cast<void>(sizeof(::pork::detail::pre(__VA_ARGS__)))
// Only a contract: in the program it is true (the member is not read).
#define PORK_ACTIVE(...) (static_cast<void>(sizeof(__VA_ARGS__)), true)
#define PORK_INVARIANT(...)                                     \
  bool pork_invariant() const { return (__VA_ARGS__); } \
  static_assert(true)
#endif
