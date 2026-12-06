#pragma once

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
// Klassen som en medlem hör till går inte att läsa ur det fullständiga namnet
// (`std::basic_string::size` är både std::string och std::wstring), så den
// följer med i samma sträng som en etikett efter kGroupMark, genom
// klassningen och Silver, och syns bara i den korta formen.
inline constexpr char kGroupMark = '\x1f';

// `text` med etiketten `group` (tom: utan etikett).
std::string withGroup(std::string text, const std::string& group);
// Antagandet utan etikett.
std::string_view assumptionText(std::string_view assumption);

// Standardens alias för en specialisering med standardargument efter
// teckentypen: ("std::basic_string", "char") -> "std::string",
// ("std::basic_ostream", "wchar_t") -> "std::wostream"; annars tomt.
std::string standardAlias(std::string_view classTemplate, std::string_view charType);

// Den fullständiga formen: varje namn en gång, i bokstavsordning.
std::vector<std::string> fullAssumptions(const std::set<std::string>& assumptions);
// Den korta formen: andra sorters antaganden först (`output std::cout`,
// `throws E`, `std::vector size <= 16`), oförändrade, sedan klasser och fria
// funktioner i bokstavsordning. std::allocator stryks när en typ som äger en
// allokator finns i listan, std::char_traits när en sträng-, vy- eller
// strömtyp finns.
std::vector<std::string> shortAssumptions(const std::set<std::string>& assumptions);

}  // namespace pork
