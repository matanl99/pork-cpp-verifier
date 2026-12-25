#include "ShieldInventory.hpp"

#include <gtest/gtest.h>

#include <string>

using namespace pork::shield;

namespace {

// A small program inventory as app/shield_build.py writes it, with the
// given text in place of the marker.
std::string program(const std::string& format = "1", const std::string& extra = "",
                    const std::string& unitExtra = "") {
  return R"({"format": )" + format + R"(, "plan": "/p/plan.json", "compiler": "clang version 23",
  "product": "program", "flags": ["-O0"], "link": ["ld.lld"], "trace": ["unit1.o"],
  "files": {"product": "aa", "unit1.o": "bb"}, "archives": {}, "unused": [], "specification": [],
  "external": ["start.o"],)" + extra + R"(
  "units": {"unit1.o": {"source": "/p/a.cpp", "build": "cc", "command": ["clang++"],
    "symbols": ["_Z1fv", "main"], "interface": [], "calls": {"_Z1fv": ["strlen"]}, "outside": {},
    "std_code": {}, "inline": {"_ZN1S1gEv": {"calls": [], "outside": ["_Z1hv"], "std_code": [], "std": false}}, "thunks": {})" +
         unitExtra + R"(}}})";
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
  EXPECT_EQ(unit.calls.at("_Z1fv"), std::vector<std::string>{"strlen"});
  EXPECT_EQ(unit.reached.at("_ZN1S1gEv").outside, std::vector<std::string>{"_Z1hv"});
  EXPECT_FALSE(inv.std);
  EXPECT_FALSE(inv.runtime);
}

TEST(ShieldInventory, AnotherFormatSaysSoBeforeAnythingElse) {
  // An old inventory has no format, and other keys than this one: the
  // format is the reason given, not the first key that differs.
  auto old = read(R"({"plan": "/p/plan.json", "units": {}})");
  EXPECT_FALSE(old.inventory);
  EXPECT_EQ(old.error, "built by another inventory format (none, this pork reads 1): rebuild the directory");
  auto newer = read(program("2"));
  EXPECT_FALSE(newer.inventory);
  EXPECT_EQ(newer.error, "built by another inventory format (2, this pork reads 1): rebuild the directory");
}

TEST(ShieldInventory, UnknownMissingOrMistypedKeysAreNamed) {
  auto unknown = read(program("1", R"( "extra": [],)"));
  EXPECT_FALSE(unknown.inventory);
  EXPECT_EQ(unknown.error, "inventory: unknown key 'extra'");
  auto inUnit = read(program("1", "", R"(, "new_fact": {})"));
  EXPECT_FALSE(inUnit.inventory);
  EXPECT_EQ(inUnit.error, "inventory units.unit1.o: unknown key 'new_fact'");
  std::string text = program();
  text.replace(text.find(R"("interface": [], )"), std::string(R"("interface": [], )").size(), "");
  auto missing = read(text);
  EXPECT_FALSE(missing.inventory);
  EXPECT_EQ(missing.error, "inventory units.unit1.o: missing key 'interface'");
  text = program();
  text.replace(text.find(R"(["strlen"])"), std::string(R"(["strlen"])").size(), R"("strlen")");
  auto mistyped = read(text);
  EXPECT_FALSE(mistyped.inventory);
  EXPECT_EQ(mistyped.error, "inventory units.unit1.o.calls._Z1fv: not a list");
}

TEST(ShieldInventory, ProductIsProgramOrLibraryWithItsFile) {
  std::string text = program();
  text.replace(text.find(R"("program")"), std::string(R"("program")").size(), R"("library")");
  EXPECT_EQ(read(text).error, "inventory archive: not a string");
  auto named = read(program("1", R"( "archive": "libgeo.a",)"));
  EXPECT_EQ(named.error, "inventory archive: only a library product has an archive");
  EXPECT_EQ(read(program("1", R"( "support": [],)")).error,
            "inventory support: only a library product has support names");
  text = program("1", R"( "archive": "libgeo.a",)");
  text.replace(text.find(R"("program")"), std::string(R"("program")").size(), R"("library")");
  EXPECT_EQ(read(text).error, "inventory support: not a list");
  text = program("1", R"( "archive": "libgeo.a", "support": ["memcpy"],)");
  text.replace(text.find(R"("program")"), std::string(R"("program")").size(), R"("library")");
  auto library = read(text);
  EXPECT_FALSE(library.inventory);
  EXPECT_EQ(library.error, "inventory files: no product file");
  text.replace(text.find(R"("product": "aa")"), std::string(R"("product": "aa")").size(), R"("libgeo.a": "aa")");
  library = read(text);
  ASSERT_TRUE(library.inventory) << library.error;
  EXPECT_EQ(library.inventory->artifact(), "libgeo.a");
  EXPECT_EQ(library.inventory->support, std::vector<std::string>{"memcpy"});
  text = program();
  text.replace(text.find(R"("program")"), std::string(R"("program")").size(), R"("plugin")");
  EXPECT_EQ(read(text).error, "inventory product: not program or library");
}
