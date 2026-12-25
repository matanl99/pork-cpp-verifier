#pragma once

#include "ShieldClasses.hpp"

#include <llvm/Support/JSON.h>

#include <algorithm>

#include <map>
#include <optional>
#include <string>
#include <vector>

namespace pork::shield {

// The inventory a Shield delivery directory carries (inventory.json), as
// app/shield_build.py writes it and docs/shield.md "The inventory"
// describes it. Read in one place: a key that is missing, unknown or of
// another type makes the inventory unreadable.
inline constexpr int kInventoryFormat = 4;

struct InventoryFile {
  // One compiled source of the product.
  struct Unit {
    std::string source;
    std::string build;  // the identity of its inputs, command and output
    std::vector<std::string> command;
    std::vector<std::string> symbols;    // its functions, by linker name
    std::vector<std::string> interface;  // SHD-17: those a library exports
    CodeGraph graph;                     // SHD-15: what the classes are drawn from
    // SHD-15: each this-adjusting thunk that only forwards, with the
    // function it forwards to.
    std::map<std::string, std::string> thunks;
  };
  // SHD-15: the named standard library.
  struct Std {
    std::string library;
    std::vector<std::string> versions;
    std::map<std::string, std::string> files;  // path -> sha256
    std::vector<std::string> members;          // archive members the link took
  };
  // pork's runtime (app/shield_runtime.c), proved by the builder.
  struct Runtime {
    std::string object;
    std::string build;
    std::vector<std::string> command;
    std::string prover;
    std::map<std::string, std::string> functions;  // name -> what it does
    std::string notStone;                          // why it is proved, not analysed
  };

  int format = 0;
  std::string plan;
  std::string compiler;
  std::string product;  // "program" or "library" (SHD-17)
  std::string archive;  // SHD-17: a library's archive file (lib<name>.a or product.a); empty for a program
  // SHD-17: what the compiler emits for a library's language that the
  // client's link supplies (memcpy, __divti3); empty for a program.
  std::vector<std::string> support;
  // A program linked without a standard library: the weak definitions the
  // link took (inline code, which a walk must have reached).
  std::vector<std::string> linkedWeak;
  std::vector<std::string> flags;
  std::vector<std::string> link;
  std::vector<std::string> trace;
  std::map<std::string, Unit> units;              // object -> unit
  std::map<std::string, std::string> files;       // delivery file -> sha256
  std::map<std::string, std::vector<std::string>> archives;  // archive -> members
  std::vector<std::string> unused;
  // SHD-3: the sources only a specification uses (a Diamond reference),
  // analysed with the product: source -> the digest of its text.
  std::map<std::string, std::string> specification;
  std::vector<std::string> external;
  std::optional<Std> std;
  std::optional<Runtime> runtime;

  bool library() const { return product == "library"; }
  // A C++ product (its language, -std=c++NN): its inline code is walked
  // also without a standard library.
  bool cxx() const {
    return std::ranges::any_of(flags, [](const std::string& f) { return f.starts_with("-std=c++"); });
  }
  // The delivery file that is the product.
  std::string artifact() const { return library() ? archive : "product"; }
};

// The inventory in value, or why it cannot be read.
struct InventoryRead {
  std::optional<InventoryFile> inventory;
  std::string error;
};
InventoryRead readInventory(const llvm::json::Value& value);

}  // namespace pork::shield
