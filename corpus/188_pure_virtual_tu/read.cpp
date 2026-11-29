// Kropparna som konstruktorerna i ctor.cpp når ligger här, i en annan TU.
#include "port.hpp"

// rules: STN-115, STN-52
// expect: stone: assuming dispatch Port::get
unsigned read(const Port& p) { return p.get(); }

// rules: STN-115, STN-52
// expect: stone: assuming dispatch Port::get
unsigned ViaMember::helper() const { return get(); }
