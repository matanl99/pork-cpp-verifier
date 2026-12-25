// SHD-15: the classes of the code a product object's functions reach,
// from the object's code graph alone (its symbols and relocations, as the
// Shield builder records them). The analysis settles the rest: which of
// the code named in std's namespaces is the project's (Run::match).
#pragma once

#include <map>
#include <set>
#include <string>
#include <vector>

namespace pork::shield {

// One object's code as the linker sees it.
struct CodeGraph {
  struct Symbol {
    std::string section;
    bool code = false;  // a function, not data
  };
  std::map<std::string, Symbol> symbols;  // defined symbols, by linker name
  // Per section, the names its relocations refer to: symbols, or a
  // section's name for a reference to a local symbol or unnamed data.
  std::map<std::string, std::set<std::string>> relocations;
};

// What one function's code reaches.
struct Reach {
  std::set<std::string> entries;  // library functions it refers to directly (class 2)
  std::set<std::string> outside;  // project code outside the inventory it reaches (class 6)
  std::set<std::string> stdCode;  // code it reaches whose name is in std's namespaces
  bool operator==(const Reach&) const = default;
};

struct ObjectClasses {
  std::map<std::string, Reach> product;  // per product function
  // The other functions of the object the walks reach, each with its own
  // walk (the inline rule: the analysis tells the project's from the
  // library's).
  std::map<std::string, Reach> reached;
  std::set<std::string> implementation;  // std code covered std code reaches (classes 3 and 5)
  // The project's virtual tables that name library code (code no analysed
  // call names), with that code.
  std::map<std::string, std::set<std::string>> tablesWithLibraryCode;
  std::vector<std::string> unreached;  // code of the object no product function reaches
};

// The classes for the product functions of one object. own holds the
// product functions of every object of the product: a product function
// stops a walk, since it is analysed itself. The project's virtual tables
// in the object are roots too: a client of a library, or a dispatch
// elsewhere in a program, may call any entry (an implicit virtual
// destructor is referred to by its table alone).
ObjectClasses classifyObject(const CodeGraph& graph, const std::vector<std::string>& product,
                             const std::set<std::string>& own);

// Names in std's implementation namespaces (std, __gnu_cxx, __cxxabiv1),
// by the Itanium name, also for local entities of their functions.
bool stdName(const std::string& name);

}  // namespace pork::shield
