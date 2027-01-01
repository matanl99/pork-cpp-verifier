#pragma once

#include <compare>
#include <concepts>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace pork {

// Antagandena i en dom (Verdict::assumptions) har två former i rapporten:
// den fullständiga (--assumptions=full), namn för namn som i trust-filerna
// (`std::basic_string::size`, `type std::allocator`), och den korta
// (standard), där betrodda medlemmar skrivs som sin klass med standardens
// alias (`std::string`) och typer som bara följer med en annan stryks.
//
// The class a member belongs to cannot be read from the full name
// (`std::basic_string::size` is both std::string and std::wstring), so it
// goes along as the assumption's group, through classification and Silver,
// and shows only in the short form.
// What an assumption limits (--verdicts-out, docs/verdicts.md):
// - trusted: a trusted function or type the proof rests on (`std::vector::at`,
//   `type std::allocator`, `throws std::domain_error`, `std::format result unknown`,
//   `trusted field Channel::handle_`);
// - io: input or output outside the program (`input std::cin`, `output std::cout`);
// - bound: a bound of the model, inputs above it are not proved
//   (`std::vector size <= 16`, `std::span size <= 16 for 'src'`);
// - derived: a bound that every run keeps (`std::vector size <= PTRDIFF_MAX /
//   element size`, a loop with a constant count from the code, `loop at line 9:
//   64 iterations`, whose counter the proof still checks);
// - contract: the contract of a trusted function from a --contracts file,
//   whose postcondition the proof assumes and nobody proved (`the contract
//   of half`, SLV-21);
// - unknown: none of these (a new kind pork does not classify yet).
enum class AssumptionKind { trusted, io, bound, derived, contract, unknown };
// SLV-21: the assumption that a proof used the contract of `function`.
inline constexpr std::string_view kContractOf = "the contract of ";
// SLV-253: the short form groups missing library frames by this assumption.
inline constexpr char kEveryFrame[] = " has every frame";
AssumptionKind assumptionKind(std::string_view assumption);

// Where an assumption comes from: who vouches for it.
// - analysis: pork's own model (a bound, input and output, a derived bound);
// - attribute: the source says so (PORK_TRUSTED on a body or declaration,
//   a trusted field);
// - trustList: a trust list names it (--trust, or pork's data for std);
// - contract: a --contracts file promises a trusted function's
//   postcondition (SLV-21);
// - receipt: another library's receipt (STN-228).
enum class AssumptionSource { analysis, attribute, trustList, contract, receipt };
std::string_view sourceName(AssumptionSource source);

// One assumption a verdict rests on: what is assumed (its text, with the
// class of a member and what a trusted function declares), what kind it
// is, and where it comes from. The kind is decided once, from the text,
// when it is made; every reader asks `kind`, not the text.
struct Assumption {
  std::string text;   // the full form, as the trust files name it
  std::string group;  // short form class or stack completeness assumption (SLV-253), or empty
  std::string claim;  // STN-258: what a trusted function declares, or empty
  AssumptionKind kind = AssumptionKind::unknown;
  AssumptionSource source = AssumptionSource::analysis;
  Assumption() = default;
  // A text alone (a bound of the model, a trusted name without a class).
  Assumption(std::string t) : text(std::move(t)) { decide(); }
  Assumption(const char* t) : text(t) { decide(); }
  Assumption(std::string t, std::string g, std::string c = {})
      : text(std::move(t)), group(std::move(g)), claim(std::move(c)) {
    decide();
  }
  // Made where the trust is decided, with who vouches for it.
  static Assumption trusted(std::string name, std::string group, std::string claim, AssumptionSource from) {
    Assumption a(std::move(name), std::move(group), std::move(claim));
    a.source = from;
    return a;
  }
  // SLV-21: a proof used the contract of a trusted function.
  static Assumption contractOf(std::string_view function) {
    return Assumption(std::string(kContractOf) + std::string(function));
  }
  Assumption from(AssumptionSource s) const {
    Assumption a = *this;
    a.source = s;
    return a;
  }
  // Text first: the order of the full form, and one text's entries lie
  // next to each other. The kind follows from the text, and where it came
  // from does not make it another assumption: the first source stands.
  std::strong_ordering operator<=>(const Assumption& o) const {
    if (auto c = text <=> o.text; c != 0) return c;
    if (auto c = group <=> o.group; c != 0) return c;
    return claim <=> o.claim;
  }
  bool operator==(const Assumption& o) const { return text == o.text && group == o.group && claim == o.claim; }
  // As a verdict shows it: the text, and what was declared after it.
  std::string shown() const { return claim.empty() ? text : text + " (" + claim + ")"; }

 private:
  void decide() {
    kind = assumptionKind(text);
    source = kind == AssumptionKind::trusted    ? AssumptionSource::trustList
             : kind == AssumptionKind::contract ? AssumptionSource::contract
                                                : AssumptionSource::analysis;
  }
};
// Looks up by text as well: `contains("std::async")`.
struct AssumptionLess {
  using is_transparent = void;
  bool operator()(const Assumption& a, const Assumption& b) const { return a < b; }
  template <class K>
    requires std::convertible_to<const K&, std::string_view>
  bool operator()(const Assumption& a, const K& b) const {
    return std::string_view(a.text) < std::string_view(b);
  }
  template <class K>
    requires std::convertible_to<const K&, std::string_view>
  bool operator()(const K& a, const Assumption& b) const {
    return std::string_view(a) < std::string_view(b.text);
  }
};
using Assumptions = std::set<Assumption, AssumptionLess>;

// Standardens alias för en specialisering med standardargument efter
// teckentypen: ("std::basic_string", "char") -> "std::string",
// ("std::basic_ostream", "wchar_t") -> "std::wostream"; annars tomt.
std::string standardAlias(std::string_view classTemplate, std::string_view charType);

// Den fullständiga formen: varje namn en gång, i bokstavsordning.
std::vector<std::string> fullAssumptions(const Assumptions& assumptions);
// Den korta formen: andra sorters antaganden först (`output std::cout`,
// `throws E`, `std::vector size <= 16`), oförändrade, sedan klasser och fria
// funktioner i bokstavsordning. std::allocator stryks när en typ som äger en
// allokator finns i listan, std::char_traits när en sträng-, vy- eller
// strömtyp finns.
std::vector<std::string> shortAssumptions(const Assumptions& assumptions);

// STN-228: an assumption that is a name (a function, a class), operator
// forms included (`C::operator int`, `operator new`): the client's trust
// list decides it, not the library's.
bool isFunctionName(std::string_view assumption);
// STN-257: a trusted field the verdict rests on.
inline bool trustedField(const Assumption& a) { return a.text.starts_with("trusted field "); }
std::string_view kindName(AssumptionKind kind);

}  // namespace pork
