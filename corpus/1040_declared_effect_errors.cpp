// STN-258: a PORK_EFFECT that does not hold is an analysis error at the
// mark; the run ends with 2.

#include <pork/annotations.hpp>

#include <string_view>

// rules: STN-258
// expect-error: PORK_EFFECT(reads) on 'analysed', which pork analyses: only a PORK_TRUSTED function declares its effects
PORK_EFFECT(reads) int analysed(int a) { return a; }

// rules: STN-258
// expect-error: unknown effect 'quiet' (the words of summaries/std.txt)
PORK_TRUSTED PORK_EFFECT(quiet) int unknown_word(int a);

// rules: STN-258
// expect-error: effect 'access' on a trusted function is not supported yet (reads, self)
PORK_TRUSTED PORK_EFFECT(access) int not_yet(int a);

// rules: STN-258
// expect-error: PORK_EFFECT(self) on 'no_object', which has no object
PORK_TRUSTED PORK_EFFECT(self) int no_object(int a);

// rules: STN-258
// expect-error: the result of 'borrowed' is not void or a number
PORK_TRUSTED PORK_EFFECT(reads) std::string_view borrowed(std::string_view s);

// rules: STN-258
// expect-error: PORK_EFFECT(reads) on 'through_pointer', which has the pointer parameter 'p'
PORK_TRUSTED PORK_EFFECT(reads) int through_pointer(const int* p);

// rules: STN-258
// expect-error: PORK_EFFECT written twice with different words ('reads', 'self')
PORK_TRUSTED PORK_EFFECT(reads) int twice(int a);
PORK_TRUSTED PORK_EFFECT(self) int twice(int a);
