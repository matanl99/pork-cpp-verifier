// An operator called with function-call notation, `operator<<(std::cout, ...)`:
// the check for an output call to fprintf asked the function for a simple
// name, which an operator does not have (an assertion in a debug build). The
// form itself is not Stone: the result of the call is a stream that is not
// used as one.
#include <iostream>

// rules: STN-170
// expect: not-stone: expression of type basic_ostream<char, std::char_traits<char>> (CallExpr)
void explicit_operator_call() { operator<<(std::cout, "text\n"); }
