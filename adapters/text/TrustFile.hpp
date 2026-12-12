#pragma once

#include "Facts.hpp"

#include <expected>
#include <istream>
#include <string>
#include <string_view>

namespace pork {

// Trust-fil: ett kvalificerat funktionsnamn (utan templateargument) per rad,
// t.ex. `std::fabs` eller `hypot`. Tomma rader och `#`-kommentarer ignoreras,
// liksom blanktecken runt namnet.
//
//   std::fabs              funktion
//   std::optional::*       alla medlemmar i std::optional
//   type std::optional     std::optional<T> är en värdetyp när T är det
//   arguments lib::lookup  betrodd, och skriver bara genom sina argument
//                          (STN-152): antagandet heter `arguments lib::lookup`
//   fields lib::Table      methods of lib::Table that do not touch its bad
//                          fields may write the others (STN-180): the
//                          assumption is `fields lib::Table`
TrustList parseTrustList(std::istream& in);

std::expected<TrustList, std::string> loadTrustList(const std::string& path);

// Lägger posterna i `more` till `into` (flera --trust-filer, inbyggd std-trust).
void mergeTrustList(TrustList& into, const TrustList& more);

// Den inbyggda std-trust-filen (summaries/std.trust, inbyggd vid bygget).
// Gäller utan flagga; `--no-std-trust` stänger av den.
std::string_view builtinStdTrustText();
TrustList builtinStdTrust();

}  // namespace pork
