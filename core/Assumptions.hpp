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
struct Assumption {
  std::string text;   // the full form, as the trust files name it
  std::string group;  // the class in the short form (`std::string`), or empty
  std::string claim;  // STN-258: what a trusted function declares, or empty
  Assumption() = default;
  // A text alone (a bound of the model, a trusted name without a class).
  Assumption(std::string t) : text(std::move(t)) {}
  Assumption(const char* t) : text(t) {}
  Assumption(std::string t, std::string g, std::string c = {})
      : text(std::move(t)), group(std::move(g)), claim(std::move(c)) {}
  // Text first: the order of the full form, and one text's entries lie
  // next to each other.
  std::strong_ordering operator<=>(const Assumption&) const = default;
  bool operator==(const Assumption&) const = default;
  // As a verdict shows it: the text, and what was declared after it.
  std::string shown() const { return claim.empty() ? text : text + " (" + claim + ")"; }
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
AssumptionKind assumptionKind(std::string_view assumption);
// STN-228: an assumption that is a name (a function, a class), operator
// forms included (`C::operator int`, `operator new`): the client's trust
// list decides it, not the library's.
bool isFunctionName(std::string_view assumption);
// STN-257: a trusted field the verdict rests on.
inline bool trustedField(const Assumption& a) { return a.text.starts_with("trusted field "); }
std::string_view kindName(AssumptionKind kind);

}  // namespace pork
