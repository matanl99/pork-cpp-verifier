// pork-args: --silver --unwind=3
//
// SLV-127, search loops: a loop whose rounds carry nothing to the next
// round (a round that goes on writes nothing declared outside it) is
// proved as one round at any position, or no round that leaves. With
// --unwind=3 an unrolled loop stops at `loop proof reached the unrolling limit of 3
// steps`, so a loop that is not a search loop shows that finding; a
// loop over a std::vector ends within the model's sizes (SLV-81) and is
// unrolled to them, so it is silver only up to --vector-bound. A round of
// statements that writes only locals it can havoc goes by induction
// instead (SLV-125), with no bound.

// std-trust: builtin
#include <array>
#include <cstddef>
#include <cstdint>
#include <pork/annotations.hpp>
#include <vector>

namespace search {

// rules: SLV-127
// expect: silver: assuming
bool all_positive(const std::vector<int>& v) {
    for (int x : v)
        if (x <= 0) return false;
    return true;
}

// The counter form: k < v.size(), ++k, k only read.
// rules: SLV-127
// expect: silver: assuming
std::size_t index_of(const std::vector<int>& v, int want) {
    for (std::size_t k = 0; k < v.size(); ++k)
        if (v[k] == want) return k;
    return v.size();
}

// A run-time error in a round is found at any position.
// rules: SLV-127
// expect: stone: not silver: division by zero
bool any_small_share(const std::vector<int>& v) {
    for (int x : v)
        if (100 / x < 7) return true;
    return false;
}

// Variables of the round, and a const member function of the element.
struct Crate {
    std::uint8_t weight;
    std::uint8_t count;
    // rules: SLV-2
    // expect: silver
    [[nodiscard]] bool empty() const { return count == 0; }
};

// rules: SLV-127
// expect: silver: assuming
bool fits(const std::vector<Crate>& crates, int limit) {
    for (const Crate& c : crates) {
        if (c.empty()) continue;
        const int load = c.weight * c.count;
        if (load > limit) return false;
    }
    return true;
}

// A round that leaves may write: after the loop the state is the one that
// round leaves (or the one before the loop).
// rules: SLV-127
// expect: silver: assuming
int first_large(const std::vector<int>& v) {
    int found = -1;
    for (int x : v) {
        if (x > 9 && x < 1000) {
            found = x;
            break;
        }
    }
    return found * 2;
}

// The same without the upper bound: found * 2 may overflow after the loop.
// rules: SLV-127
// expect: stone: not silver: arithmetic overflow
int first_large_unbounded(const std::vector<int>& v) {
    int found = -1;
    for (int x : v) {
        if (x > 9) {
            found = x;
            break;
        }
    }
    return found * 2;
}

// Over a field of a non-const parameter; the round that leaves writes it.
struct Spot {
    int x;
};
struct Field {
    std::vector<Spot> spots;
    int goal;
    bool flag;
};

// rules: SLV-127
// expect: silver: assuming
void flag_goal(Field& f) {
    for (const Spot& s : f.spots) {
        if (s.x == f.goal) {
            f.flag = true;
            return;
        }
    }
}

// A type invariant with a search loop: assumed on entry and checked on exit,
// it shall give the same result both times. The search model is used only
// in the proof of the function itself (has_age, bump, sane); called, the
// loop is unrolled (an owned array of 8, within its fixed bound).
class Flock {
public:
    // rules: SLV-127
    // expect: silver: assuming
    [[nodiscard]] bool sane() const {
        for (int a : ages)
            if (a < 0) return false;
        return true;
    }
    // rules: SLV-19
    // expect: silver: assuming
    PORK_INVARIANT(sane());

    // rules: SLV-127
    // expect: silver: assuming
    [[nodiscard]] bool has_age(int age) const {
        for (int a : ages)
            if (a == age) return true;
        return false;
    }

    // rules: SLV-127
    // expect: silver: assuming
    bool bump(int age) {
        PORK_PRE(age < 1000);
        for (std::size_t k = 0; k < ages.size(); ++k) {
            if (ages[k] == age) {
                ages[k] = age + 1;
                return true;
            }
        }
        return false;
    }

    // The loop over wanted is a search loop (beyond --unwind=3 unrolled);
    // the invariant around it is called, so its loop is unrolled. Were it a
    // search loop there too, the invariant assumed on entry and the one
    // checked on exit could take different rounds.
    // rules: SLV-127
    // expect: silver: assuming
    bool adopt(const std::vector<int>& wanted) {
        for (int w : wanted) {
            if (w >= 0 && w < 1000) {
                ages[0] = w;
                return true;
            }
        }
        return false;
    }

private:
    std::array<int, 8> ages{};
};

// Not search loops: the rounds carry state, so the loops are unrolled.

// A counter outside the round.
// rules: SLV-127
// expect: silver: assuming std::vector size <= 16
int count_positive(const std::vector<int>& v) {
    int count = 0;
    for (int x : v)
        if (x > 0) ++count;
    return count;
}

// A reference of the round to a variable outside it.
// rules: SLV-127
// expect: silver: assuming std::vector size <= 16
int alias_total(const std::vector<int>& v) {
    int total = 0;
    for (int x : v) {
        int& t = total;
        if (x > 0 && x < 100 && t < 10000) t += x;
    }
    return total;
}

// rules: SLV-2
// expect: silver
void add_into(int& total, int x) {
    if (x > 0 && x < 100 && total < 10000) total += x;
}

// A write through a T& argument.
// rules: SLV-127, SLV-125
// expect: silver: assuming std::vector size <= PTRDIFF_MAX / element size
int call_total(const std::vector<int>& v) {
    int total = 0;
    for (int x : v) add_into(total, x);
    return total;
}

// A non-const member function of a variable outside the round.
// rules: SLV-127
// expect: silver: assuming std::vector size <= 16
std::size_t copy_small(const std::vector<int>& v) {
    std::vector<int> small;
    for (int x : v)
        if (x < 10) small.push_back(x);
    return small.size();
}

// The write is in a block that goes on (continue) before its return.
// rules: SLV-127, SLV-125
// expect: silver: assuming std::vector size <= PTRDIFF_MAX / element size
int skip_then_stop(const std::vector<int>& v) {
    int seen = 0;
    for (int x : v) {
        if (x > 0) {
            if (x < 100 && seen < 10000) {
                seen += x;
                continue;
            }
            return seen;
        }
    }
    return seen;
}

// A break that leaves only the inner loop: the outer rounds carry `hits`.
// rules: SLV-127, SLV-125
// expect: silver: assuming std::vector size <= PTRDIFF_MAX / element size
int matches(const std::vector<int>& v, const std::array<int, 4>& w) {
    int hits = 0;
    for (int x : v) {
        for (int y : w) {
            if (y == x && hits < 1000) {
                hits += 1;
                break;
            }
        }
    }
    return hits;
}

// A by-value parameter written in the round.
// rules: SLV-127, SLV-125
// expect: silver: assuming std::vector size <= PTRDIFF_MAX / element size
bool shrinking(const std::vector<int>& v, int limit) {
    PORK_PRE(limit > 0 && limit < 1000);
    for (int x : v) {
        if (limit > 0) limit = limit - 1;
        if (x > limit) return false;
    }
    return true;
}

// A write in the condition of an if.
// rules: SLV-127, SLV-125
// expect: silver: assuming std::vector size <= PTRDIFF_MAX / element size
int last_seen(const std::vector<int>& v) {
    int last = 0;
    for (int x : v)
        if ((last = x) > 1000) return 0;
    return last;
}

// The element by non-const reference writes the data.
// rules: SLV-127
// expect: silver: assuming std::vector size <= 16
void clear_negative(std::vector<int>& v) {
    for (int& x : v)
        if (x < 0) x = 0;
}

// The counter written in the round.
// rules: SLV-127
// expect: stone: not silver: loop proof reached the unrolling limit of 3 steps
std::size_t skip_pairs(const std::vector<int>& v) {
    std::size_t n = 0;
    for (std::size_t k = 0; k < v.size(); ++k) {
        if (v[k] == 0) return n;
        if (k + 1 < v.size()) k = k + 1;
    }
    return n;
}

// A non-const member function of the object itself (an implicit this).
class Tally {
public:
    // rules: SLV-2
    // expect: silver
    void note() {
        if (seen < 1000) seen += 1;
    }

    // rules: SLV-127
    // expect: silver: assuming std::vector size <= 16
    int note_all(const std::vector<int>& v) {
        for (int x : v)
            if (x > 0) note();
        return seen;
    }

private:
    int seen = 0;
};

}  // namespace search
