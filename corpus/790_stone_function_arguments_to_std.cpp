// std-trust: builtin
//
// STN-79, STN-203: the name of a function or a local function pointer as
// the callable of a std algorithm that calls it before it returns.

#include <algorithm>
#include <execution>
#include <vector>

namespace callables {

// rules: STN-203
// expect: stone
int twice(int v) { return 2 * v; }
// rules: STN-203
// expect: stone
int negate(int v) { return -v; }
// rules: STN-203
// expect: stone
void look(int) {}

int* shared_cell;
// rules: STN-23
// expect: not-stone: uses variable 'callables::shared_cell' with static storage
int reads_global(int v) { return *shared_cell + v; }

// rules: STN-79, STN-203
// expect: stone: assuming
void chosen(std::vector<int>& v, bool flip) {
    int (*f)(int) = twice;
    if (flip) f = &negate;
    std::transform(v.begin(), v.end(), v.begin(), f);
}

// rules: STN-79
// expect: stone: assuming
void visit_each(const std::vector<int>& v) { std::for_each(v.begin(), v.end(), look); }

// rules: STN-79, STN-203
// expect: stone: assuming
void visit_each_through(const std::vector<int>& v) {
    void (*f)(int) = look;
    std::for_each(v.begin(), v.end(), f);
}

// rules: STN-203
// expect: not-stone: 'f' is given something other than the name of a function
void empty_pointer(std::vector<int>& v) {
    int (*f)(int) = nullptr;
    std::transform(v.begin(), v.end(), v.begin(), f);
}

// rules: STN-203
// expect: not-stone: calls non-stone
void target_not_stone(std::vector<int>& v) {
    int (*f)(int) = twice;
    f = reads_global;
    std::transform(v.begin(), v.end(), v.begin(), f);
}

// rules: STN-203, STN-204
// expect: not-stone: with an execution policy
void parallel(std::vector<int>& v) {
    int (*f)(int) = twice;
    std::transform(std::execution::par, v.begin(), v.end(), v.begin(), f);
}

// rules: STN-203
// expect: not-stone: 'f' is used other than to be called or assigned the name of a function
void copied(std::vector<int>& v) {
    int (*f)(int) = twice;
    int (*g)(int) = f;
    std::transform(v.begin(), v.end(), v.begin(), g);
}

// rules: STN-79
// expect: not-stone: 'kept' is given something other than the name of a function
void kept_result(const std::vector<int>& v) {
    auto kept = std::for_each(v.begin(), v.end(), look);
    kept(1);
}

}  // namespace callables
