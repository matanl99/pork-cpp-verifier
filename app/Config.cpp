#include "Config.hpp"

#include <toml++/toml.hpp>

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <initializer_list>
#include <string_view>
#include <utility>

namespace pork {
namespace {
namespace fs = std::filesystem;

std::optional<fs::path> userConfig() {
  if (const char* xdg = std::getenv("XDG_CONFIG_HOME"); xdg && fs::path(xdg).is_absolute())
    return fs::path(xdg) / "pork/config.toml";
  if (const char* home = std::getenv("HOME"); home && *home)
    return fs::path(home) / ".config/pork/config.toml";
  return std::nullopt;
}

// Each setter accepts just its TOML type. In particular, true is not a job count.
std::string_view readSetting(AnalysisConfig& config, std::string_view group,
                             std::string_view name, const toml::node& node) {
  auto number = [&](std::optional<unsigned>& dest) -> std::string_view {
    auto n = node.value_exact<std::int64_t>();
    if (!n || !std::in_range<unsigned>(*n)) return "expected an unsigned integer";
    dest = static_cast<unsigned>(*n);
    return {};
  };
  auto boolean = [&](std::optional<bool>& dest) -> std::string_view {
    auto b = node.value_exact<bool>();
    if (!b) return "expected true or false";
    dest = *b;
    return {};
  };
  auto choice = [&](std::optional<std::string>& dest, std::initializer_list<std::string_view> choices,
                    std::string_view why) -> std::string_view {
    auto value = node.value_exact<std::string>();
    if (!value || !std::ranges::contains(choices, *value)) return why;
    dest = *value;
    return {};
  };

  if (group == "analysis") {
    if (name == "level")
      return choice(config.level, {"bronze", "silver", "gold", "diamond", "all"},
                    "expected bronze, silver, gold, diamond or all");
    if (name == "jobs") return number(config.jobs);
  } else if (group == "output") {
    auto& o = config.output;
    if (name == "ai_output") return boolean(o.aiOutput);
    if (name == "progress") return choice(o.progress, {"auto", "yes", "no"}, "expected auto, yes or no");
    if (name == "color") return choice(o.color, {"auto", "always", "never"}, "expected auto, always or never");
    if (name == "hints") return choice(o.hints, {"yes", "no"}, "expected yes or no");
    if (name == "silver_findings") return choice(o.silverFindings, {"first", "all"}, "expected first or all");
    if (name == "summary") return choice(o.summary, {"yes", "no", "units"}, "expected yes, no or units");
    if (name == "assumptions") return choice(o.assumptions, {"short", "full"}, "expected short or full");
  } else if (group == "silver") {
    auto& s = config.silver;
    if (name == "prover")
      return choice(s.prover, {"cbmc", "esbmc", "esbmc-cpp", "esbmc-cpp-native"},
                    "expected cbmc, esbmc, esbmc-cpp or esbmc-cpp-native");
    if (name == "effort") return choice(s.effort, {"quick", "normal", "thorough"}, "expected quick, normal or thorough");
    if (name == "jobs") return number(s.jobs);
    if (name == "memory") return number(s.memory);
    if (name == "timeout") return number(s.timeout);
    if (name == "budget") return number(s.budget);
    if (name == "hunt") return number(s.hunt);
    if (name == "eva") return boolean(s.eva);
    if (name == "fuzz_reach") return boolean(s.fuzzReach);
    if (name == "strict") return boolean(s.strict);
    if (name == "counterexample") return boolean(s.counterexample);
  }
  return "unknown setting";
}

std::expected<void, std::string> merge(AnalysisConfig& config, const fs::path& path, bool required) {
  std::error_code ec;
  auto status = fs::status(path, ec);
  if (!required && status.type() == fs::file_type::not_found) return {};
  if (ec) return std::unexpected(path.string() + ": " + ec.message());
  if (!fs::is_regular_file(status)) return std::unexpected(path.string() + ": expected a regular file");

  toml::table doc;
  try {
    doc = toml::parse_file(path.string());
  } catch (const toml::parse_error& e) {
    return std::unexpected(std::format("{}:{}:{}: {}", path.string(), e.source().begin.line,
                                       e.source().begin.column, e.description()));
  }
  for (const auto& [section, entries] : doc) {
    auto group = section.str();
    if ((group != "analysis" && group != "silver" && group != "output") || !entries.is_table())
      return std::unexpected(std::format("{}:{}: expected [analysis], [silver] or [output], got '{}'",
                                         path.string(), section.source().begin.line, group));
    for (const auto& [key, node] : *entries.as_table()) {
      if (auto why = readSetting(config, group, key.str(), node); !why.empty())
        return std::unexpected(std::format("{}:{}: {}.{}: {}", path.string(), key.source().begin.line,
                                           group, key.str(), why));
    }
  }
  return {};
}
}  // namespace

std::expected<AnalysisConfig, std::string> loadConfig(const std::optional<std::string>& path) {
  AnalysisConfig config;
  if (path) {
    if (auto r = merge(config, *path, true); !r) return std::unexpected(r.error());
  } else {
    if (const char* skip = std::getenv("PORK_NO_CONFIG"); skip && std::string_view(skip) == "1")
      return config;
    if (auto user = userConfig())
      if (auto r = merge(config, *user, false); !r) return std::unexpected(r.error());
    if (auto r = merge(config, "pork.toml", false); !r) return std::unexpected(r.error());
  }
  return config;
}

}  // namespace pork
