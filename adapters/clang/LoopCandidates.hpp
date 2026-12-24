#pragma once
#include <optional>
#include <string>

namespace pork::ctranslate {
std::optional<std::string> searchCandidate(const std::string& generator, unsigned trips, const std::string& index,
                                           const std::string& best, const std::string& skip);
}
