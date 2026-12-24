#include "ClangFactsSource.hpp"
#include <llvm/Support/JSON.h>
#include <llvm/Support/raw_ostream.h>

static llvm::json::Object query(const pork::NativeQuery& q) {
  llvm::json::Array expected;
  for (const auto& m : q.markers)
    expected.push_back(llvm::json::Object{{"line", m.line}, {"label", m.label}});
  return llvm::json::Object{{"program", q.program}, {"markers", std::move(expected)}};
}

int main(int argc, char** argv) {
  if (argc < 2) return 2;
  clang::tooling::FixedCompilationDatabase db(".", std::vector<std::string>(argv + 2, argv + argc));
  pork::ClangFactsSource source(db, {argv[1]}, PORK_CLANG_RESOURCE_DIR, {});
  source.collectNative = true;
  auto facts = source.collect();
  if (!facts) {
    llvm::errs() << facts.error() << "\n";
    return 2;
  }
  for (const auto& [id, f] : *facts) {
    const auto& d = source.nativeDecisions.at(id);
    llvm::json::Object row{{"name", f.name}};
    if (d) {
      row["arity"] = d->arity;
      row["id"] = d->identity;
      row["safety"] = query(d->safety);
      row["reach"] = query(d->reach);
    } else {
      row["reason"] = d.error();
    }
    llvm::outs() << llvm::json::Value(std::move(row)) << "\n";
  }
}
