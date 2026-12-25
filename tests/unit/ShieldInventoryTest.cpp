#include "ShieldInventory.hpp"

#include <gtest/gtest.h>

#include <set>
#include <string>

using namespace pork::shield;

namespace {

// A small program inventory as app/shield_build.py writes it, with the
// given text in place of the marker.
std::string program(const std::string& format = std::to_string(pork::shield::kInventoryFormat),
                    const std::string& extra = "",
                    const std::string& unitExtra = "") {
  return R"({"format": )" + format + R"(, "plan": "/p/plan.json", "compiler": "clang version 23",
  "product": "program", "flags": ["-O0"], "link": ["ld.lld"], "trace": ["unit1.o"],
  "files": {"product": "aa", "unit1.o": "bb"}, "archives": {}, "unused": [], "specification": {"/p/ref.cpp": "dd"},
  "external": ["start.o"], "linked_weak": [],)" + extra + R"(
  "units": {"unit1.o": {"source": "/p/a.cpp", "build": "cc", "command": ["clang++"],
    "symbols": ["_Z1fv", "main"], "interface": [],
    "graph": {"symbols": {"_Z1fv": {"section": ".text._Z1fv", "code": true},
                          "_ZTV1S": {"section": ".data.rel.ro._ZTV1S", "code": false}},
              "relocations": {".text._Z1fv": ["strlen"]}}, "thunks": {})" +
         unitExtra + R"(}}})";
}

// The same as a library: its product, and no linked weak definitions.
void asLibrary(std::string& text) {
  text.replace(text.find(R"("program")"), std::string(R"("program")").size(), R"("library")");
  const std::string weak = R"( "linked_weak": [],)";
  text.erase(text.find(weak), weak.size());
}

InventoryRead read(const std::string& text) {
  auto value = llvm::json::parse(text);
  EXPECT_TRUE(static_cast<bool>(value)) << llvm::toString(value.takeError());
  return readInventory(*value);
}

}  // namespace

TEST(ShieldInventory, ReadsAProgram) {
  auto r = read(program());
  ASSERT_TRUE(r.inventory) << r.error;
  const auto& inv = *r.inventory;
  EXPECT_FALSE(inv.library());
  EXPECT_EQ(inv.files.at("product"), "aa");
  const auto& unit = inv.units.at("unit1.o");
  EXPECT_EQ(unit.symbols, (std::vector<std::string>{"_Z1fv", "main"}));
  EXPECT_EQ(unit.graph.symbols.at("_Z1fv").section, ".text._Z1fv");
  EXPECT_TRUE(unit.graph.symbols.at("_Z1fv").code);
  EXPECT_FALSE(unit.graph.symbols.at("_ZTV1S").code);
  EXPECT_EQ(unit.graph.relocations.at(".text._Z1fv"), std::set<std::string>{"strlen"});
  // A specification source with the digest of its text (SHD-3).
  EXPECT_EQ(inv.specification, (std::map<std::string, std::string>{{"/p/ref.cpp", "dd"}}));
  EXPECT_FALSE(inv.std);
  EXPECT_FALSE(inv.runtime);
}

TEST(ShieldInventory, AnotherFormatSaysSoBeforeAnythingElse) {
  // An old inventory has no format, and other keys than this one: the
  // format is the reason given, not the first key that differs.
  auto old = read(R"({"plan": "/p/plan.json", "units": {}})");
  EXPECT_FALSE(old.inventory);
  const std::string reads = std::to_string(pork::shield::kInventoryFormat);
  EXPECT_EQ(old.error, "built by another inventory format (none, this pork reads " + reads +
                            "): rebuild the directory");
  auto earlier = read(program("2"));
  EXPECT_FALSE(earlier.inventory);
  EXPECT_EQ(earlier.error, "built by another inventory format (2, this pork reads " + reads +
                            "): rebuild the directory");
}

TEST(ShieldInventory, UnknownMissingOrMistypedKeysAreNamed) {
  auto unknown = read(program(std::to_string(pork::shield::kInventoryFormat), R"( "extra": [],)"));
  EXPECT_FALSE(unknown.inventory);
  EXPECT_EQ(unknown.error, "inventory: unknown key 'extra'");
  auto inUnit = read(program(std::to_string(pork::shield::kInventoryFormat), "", R"(, "new_fact": {})"));
  EXPECT_FALSE(inUnit.inventory);
  EXPECT_EQ(inUnit.error, "inventory units.unit1.o: unknown key 'new_fact'");
  std::string text = program();
  text.replace(text.find(R"("interface": [],)"), std::string(R"("interface": [],)").size(), "");
  auto missing = read(text);
  EXPECT_FALSE(missing.inventory);
  EXPECT_EQ(missing.error, "inventory units.unit1.o: missing key 'interface'");
  text = program();
  text.replace(text.find(R"(["strlen"])"), std::string(R"(["strlen"])").size(), R"("strlen")");
  auto mistyped = read(text);
  EXPECT_FALSE(mistyped.inventory);
  EXPECT_EQ(mistyped.error, "inventory units.unit1.o.graph.relocations..text._Z1fv: not a list");
  text = program();
  text.replace(text.find(R"("code": true)"), std::string(R"("code": true)").size(), R"("code": 1)");
  EXPECT_EQ(read(text).error, "inventory units.unit1.o.graph.symbols._Z1fv.code: not true or false");
}

TEST(ShieldInventory, ProductIsProgramOrLibraryWithItsFile) {
  std::string text = program();
  asLibrary(text);
  EXPECT_EQ(read(text).error, "inventory archive: not a string");
  auto named = read(program(std::to_string(kInventoryFormat), R"( "archive": "libgeo.a",)"));
  EXPECT_EQ(named.error, "inventory archive: only a library product has an archive");
  EXPECT_EQ(read(program(std::to_string(kInventoryFormat), R"( "support": [],)")).error,
            "inventory support: only a library product has support names");
  text = program(std::to_string(kInventoryFormat), R"( "archive": "libgeo.a",)");
  asLibrary(text);
  EXPECT_EQ(read(text).error, "inventory support: not a list");
  text = program(std::to_string(kInventoryFormat), R"( "archive": "libgeo.a", "support": ["memcpy"],)");
  asLibrary(text);
  auto library = read(text);
  EXPECT_FALSE(library.inventory);
  EXPECT_EQ(library.error, "inventory files: no product file");
  text.replace(text.find(R"("product": "aa")"), std::string(R"("product": "aa")").size(), R"("libgeo.a": "aa")");
  library = read(text);
  ASSERT_TRUE(library.inventory) << library.error;
  EXPECT_EQ(library.inventory->artifact(), "libgeo.a");
  text.replace(text.find(R"("support")"), 9, R"("linked_weak": [], "support")");
  EXPECT_EQ(read(text).error, "inventory linked_weak: only a program has linked weak definitions");
  EXPECT_EQ(library.inventory->support, std::vector<std::string>{"memcpy"});
  text = program();
  text.replace(text.find(R"("program")"), std::string(R"("program")").size(), R"("plugin")");
  EXPECT_EQ(read(text).error, "inventory product: not program or library");
}
