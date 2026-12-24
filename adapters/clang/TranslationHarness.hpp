#pragma once

#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace pork::ctranslate {

// Build each initializer once. In particular assumeValid allocates loop
// numbers and records assumptions. Bind only its explicit slot, never
// arbitrary C identifiers in the finished harness.
struct TranslationHarness {
  // These holes are not valid C identifiers. Only the setup text sees
  // them. Field names, labels and already emitted C are never rewritten.
  static constexpr const char* receiverSlot = "self@";
  static constexpr const char* parameterSlot = "pork_a@";

  static bool witnessPath(std::string_view path) {
    return path.starts_with("self.") || path.starts_with("pork_a") ||
           (path.starts_with(receiverSlot) && path.substr(std::string_view(receiverSlot).size()).starts_with('.'));
  }

  struct Names {
    std::string variable;
    std::string object;
    std::string argument;
  };

  struct Input {
    std::string slot;
    std::string setup;
    Names a, b;
    bool address = false;

    Input(std::string token, std::string first, std::string second)
        : slot(std::move(token)), a{first, first, first}, b{second, second, second} {}

    void byAddress() {
      address = true;
      a.argument = "&" + a.variable;
      b.argument = "&" + b.variable;
    }

    std::string backingObject() {
      a.object = a.variable + "__obj";
      b.object = b.variable + "__obj";
      return slot + "__obj";
    }

    std::string render(const std::string& variable) const {
      std::string text = setup;
      for (std::size_t at = 0; (at = text.find(slot, at)) != std::string::npos; at += variable.size())
        text.replace(at, slot.size(), variable);
      return text;
    }
  };

  std::string params, ret;
  std::string traceInputs, uniquenessInputs;
  std::set<unsigned> traced;
  std::vector<Input> inputs;
  std::size_t firstParameter = 0;
  Input& receiver() {
    firstParameter = 1;
    return inputs.emplace_back(receiverSlot, "self", "pork_bself");
  }
  const Input& source(unsigned index) const { return inputs.at(firstParameter + index); }

  std::string setupA, setupB, argsA, argsB;

  static std::string name(unsigned index, bool second = false) {
    return (second ? "pork_b" : "pork_a") + std::to_string(index);
  }

  Input& parameter(unsigned index) {
    return inputs.emplace_back(parameterSlot, name(index), name(index, true));
  }

  void finish() {
    for (const auto& input : inputs) {
      setupA += input.render(input.a.variable);
      setupB += input.render(input.b.variable);
      argsA += (argsA.empty() ? "" : ", ") + input.a.argument;
      argsB += (argsB.empty() ? "" : ", ") + input.b.argument;
    }
  }
};

}  // namespace pork::ctranslate
