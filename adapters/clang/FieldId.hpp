#pragma once

// Ett fälts namn i flödets platser (`p.x@Point`): fältet och klassen det hör
// till. Delas av FlowBuild (--flow) och CTranslate (beroendeoraklet), som
// måste namnge platserna likadant.
//
// Klassnamnet får inte innehålla vägseparatorerna ('.', '[') eller '@'/'~':
// en namnlös klass heter "(unnamed struct at fil.cpp:39:12)", en mall kan ha
// `int[2]` (F7, granskning 2026-12-04).

#include <clang/AST/Decl.h>

#include <string>

namespace pork {

inline std::string flowFieldId(const clang::FieldDecl& f) {
  std::string cls = f.getParent()->getQualifiedNameAsString();
  for (char& ch : cls)
    if (ch == '.' || ch == '[' || ch == ']' || ch == '@' || ch == '~') ch = '_';
  // An anonymous struct or union member has no name: `n.i` with i in an
  // anonymous union of n is the place n.(anonymous).
  std::string name = f.getNameAsString();
  if (name.empty()) name = "(anonymous)";
  return name + "@" + cls;
}

}  // namespace pork
