// BRZ-4, STN-21: a requirement or a contract is not run as code, so the
// places it names are not borrowed by it. A value parameter next to a call
// that reaches a port stays allowed with PORK_DEPENDS or PORK_POST naming
// it, as without them; a parameter that is a reference does not.

#include <pork/annotations.hpp>

namespace contracts {

struct Sensor {
    virtual int read() const = 0;
    virtual ~Sensor() = default;
};

// rules: STN-21
// expect: stone: assuming
int plain(const Sensor& s, int offset) {
    return offset + s.read();
}

// rules: BRZ-4, STN-21
// expect: bronze: assuming
int with_requirement(const Sensor& s, int offset) {
    PORK_DEPENDS_RESULT(offset, s);
    return offset + s.read();
}

// rules: BRZ-4, STN-21
// expect: stone: assuming
int with_postcondition(const Sensor& s, int offset) {
    PORK_POST(int r, r == r);
    return offset + s.read();
}

// rules: BRZ-4, STN-21
// expect: bronze: assuming
void into_output(const Sensor& s, int offset, int& out) {
    PORK_DEPENDS(out, offset, s);
    out = offset + s.read();
}

// The port may change what a reference parameter refers to.
// rules: STN-21
// expect-violation
// expect: not-stone: side effect inside expression: call to 'contracts::Sensor::read' reaches a port (the expression also reads 'offset', which 'contracts::Sensor::read' may change)
int by_reference(const Sensor& s, const int& offset) {
    PORK_DEPENDS_RESULT(offset, s);
    return offset + s.read();
}

}  // namespace contracts
