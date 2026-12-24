#pragma once

namespace clang {
class CXXRecordDecl;
}

namespace pork {
// Test-only comparison. Never contributes facts to the production checker.
bool compareOwnersEnabled();
void compareOwners(const clang::CXXRecordDecl&);
}
