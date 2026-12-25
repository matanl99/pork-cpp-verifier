#include "ShieldInventory.hpp"

#include <initializer_list>
#include <set>
#include <string_view>

namespace pork::shield {
namespace {

using llvm::json::Array;
using llvm::json::Object;
using llvm::json::Value;

// Reads with a path for the message; the first error is the one kept, and
// later reads return empty values.
class Reader {
 public:
  std::string error;

  bool fail(const std::string& where, const std::string& what) {
    if (error.empty()) error = where + ": " + what;
    return false;
  }

  // o has exactly these keys, the optional ones besides.
  bool keys(const Object& o, const std::string& where, std::initializer_list<std::string_view> required,
            std::initializer_list<std::string_view> optional = {}) {
    std::set<std::string_view> allowed(required);
    allowed.insert(optional.begin(), optional.end());
    for (const auto& [key, value] : o)
      if (!allowed.contains(std::string_view(key.str()))) return fail(where, "unknown key '" + key.str() + "'");
    for (auto key : required)
      if (o.get(key) == nullptr) return fail(where, "missing key '" + std::string(key) + "'");
    return true;
  }

  const Object* object(const Value* v, const std::string& where) {
    if (v == nullptr || v->getAsObject() == nullptr) return fail(where, "not an object"), nullptr;
    return v->getAsObject();
  }

  std::string string(const Value* v, const std::string& where) {
    if (v == nullptr || !v->getAsString()) return fail(where, "not a string"), "";
    return v->getAsString()->str();
  }

  std::vector<std::string> strings(const Value* v, const std::string& where) {
    std::vector<std::string> out;
    const Array* a = v ? v->getAsArray() : nullptr;
    if (a == nullptr) return fail(where, "not a list"), out;
    for (std::size_t i = 0; i < a->size(); ++i) out.push_back(string(&(*a)[i], where + "[" + std::to_string(i) + "]"));
    return out;
  }

  std::map<std::string, std::string> stringMap(const Value* v, const std::string& where) {
    std::map<std::string, std::string> out;
    if (const auto* o = object(v, where))
      for (const auto& [key, value] : *o) out.emplace(key.str(), string(&value, where + "." + key.str()));
    return out;
  }

  std::map<std::string, std::vector<std::string>> listMap(const Value* v, const std::string& where) {
    std::map<std::string, std::vector<std::string>> out;
    if (const auto* o = object(v, where))
      for (const auto& [key, value] : *o) out.emplace(key.str(), strings(&value, where + "." + key.str()));
    return out;
  }
};

InventoryFile::Unit unit(Reader& r, const Value& value, const std::string& where) {
  InventoryFile::Unit u;
  const auto* o = r.object(&value, where);
  if (o == nullptr || !r.keys(*o, where, {"source", "build", "command", "symbols", "interface", "graph", "thunks"}))
    return u;
  u.source = r.string(o->get("source"), where + ".source");
  u.build = r.string(o->get("build"), where + ".build");
  u.command = r.strings(o->get("command"), where + ".command");
  u.symbols = r.strings(o->get("symbols"), where + ".symbols");
  u.interface = r.strings(o->get("interface"), where + ".interface");
  u.thunks = r.stringMap(o->get("thunks"), where + ".thunks");
  const std::string at = where + ".graph";
  const auto* graph = r.object(o->get("graph"), at);
  if (graph == nullptr || !r.keys(*graph, at, {"symbols", "relocations"})) return u;
  if (const auto* symbols = r.object(graph->get("symbols"), at + ".symbols"))
    for (const auto& [name, value] : *symbols) {
      const std::string sym = at + ".symbols." + name.str();
      const auto* s = r.object(&value, sym);
      if (s == nullptr || !r.keys(*s, sym, {"section", "code"})) continue;
      auto code = s->getBoolean("code");
      if (!code) r.fail(sym + ".code", "not true or false");
      u.graph.symbols.emplace(name.str(), CodeGraph::Symbol{r.string(s->get("section"), sym + ".section"), code && *code});
    }
  for (const auto& [section, names] : r.listMap(graph->get("relocations"), at + ".relocations"))
    u.graph.relocations.emplace(section, std::set<std::string>(names.begin(), names.end()));
  return u;
}

}  // namespace

InventoryRead readInventory(const Value& value) {
  Reader r;
  InventoryFile inv;
  const auto* o = r.object(&value, "inventory");
  if (o == nullptr) return {std::nullopt, r.error};
  // The format first: an inventory of another format is not read further.
  const auto format = o->getInteger("format");
  if (!format || *format != kInventoryFormat)
    return {std::nullopt, "built by another inventory format (" + (format ? std::to_string(*format) : "none") +
                              ", this pork reads " + std::to_string(kInventoryFormat) + "): rebuild the directory"};
  inv.format = static_cast<int>(*format);
  if (!r.keys(*o, "inventory",
              {"format", "plan", "compiler", "product", "flags", "link", "trace", "units", "files", "archives",
               "unused", "specification", "external"},
              {"std", "runtime", "archive", "support", "linked_weak"}))
    return {std::nullopt, r.error};
  inv.plan = r.string(o->get("plan"), "plan");
  inv.compiler = r.string(o->get("compiler"), "compiler");
  inv.product = r.string(o->get("product"), "product");
  if (inv.product != "program" && inv.product != "library") r.fail("product", "not program or library");
  // A library has its archive's name; a program has none.
  // A library has its archive's name and its support names; a program
  // has neither, and the weak definitions its link took.
  if (inv.library()) {
    inv.archive = r.string(o->get("archive"), "archive");
    inv.support = r.strings(o->get("support"), "support");
    if (o->get("linked_weak") != nullptr) r.fail("linked_weak", "only a program has linked weak definitions");
  } else if (o->get("archive") != nullptr) r.fail("archive", "only a library product has an archive");
  else if (o->get("support") != nullptr) r.fail("support", "only a library product has support names");
  else inv.linkedWeak = r.strings(o->get("linked_weak"), "linked_weak");
  inv.flags = r.strings(o->get("flags"), "flags");
  inv.link = r.strings(o->get("link"), "link");
  inv.trace = r.strings(o->get("trace"), "trace");
  if (const auto* units = r.object(o->get("units"), "units"))
    for (const auto& [obj, u] : *units) inv.units.emplace(obj.str(), unit(r, u, "units." + obj.str()));
  inv.files = r.stringMap(o->get("files"), "files");
  if (!inv.files.contains(inv.artifact())) r.fail("files", "no product file");
  inv.archives = r.listMap(o->get("archives"), "archives");
  inv.unused = r.strings(o->get("unused"), "unused");
  inv.specification = r.stringMap(o->get("specification"), "specification");
  inv.external = r.strings(o->get("external"), "external");
  if (const auto* v = o->get("std")) {
    InventoryFile::Std s;
    if (const auto* std = r.object(v, "std");
        std != nullptr && r.keys(*std, "std", {"library", "versions", "files", "members"})) {
      s.library = r.string(std->get("library"), "std.library");
      s.versions = r.strings(std->get("versions"), "std.versions");
      s.files = r.stringMap(std->get("files"), "std.files");
      s.members = r.strings(std->get("members"), "std.members");
    }
    inv.std = std::move(s);
  }
  if (const auto* v = o->get("runtime")) {
    InventoryFile::Runtime rt;
    if (const auto* runtime = r.object(v, "runtime");
        runtime != nullptr &&
        r.keys(*runtime, "runtime", {"object", "build", "command", "prover", "functions", "not_stone"})) {
      rt.object = r.string(runtime->get("object"), "runtime.object");
      rt.build = r.string(runtime->get("build"), "runtime.build");
      rt.command = r.strings(runtime->get("command"), "runtime.command");
      rt.prover = r.string(runtime->get("prover"), "runtime.prover");
      rt.functions = r.stringMap(runtime->get("functions"), "runtime.functions");
      rt.notStone = r.string(runtime->get("not_stone"), "runtime.not_stone");
    }
    inv.runtime = std::move(rt);
  }
  if (!r.error.empty()) return {std::nullopt, "inventory " + r.error};
  return {std::move(inv), ""};
}

}  // namespace pork::shield
