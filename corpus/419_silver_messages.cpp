// pork-args: --silver
//
// Översättningsmeddelanden: källtexten och platsen i stället för clangs
// klassnamn (det står sist inom parentes), och en anropare nämner bara den
// anropade som inte kan översättas och var den anropas, inte dess hinder.

// Ett uttryck som inte översätts: `int()` (värdeinitiering av en skalär).
// rules: SLV-106
// expect: stone: not silver: cannot translate to C: expression 'int()' at 419_silver_messages.cpp:11 is not supported (CXXScalarValueInitExpr)
int zero() {
  return int();
}

// Anroparen: namnet och var den anropar, inte hindret i zero.
// rules: SLV-106
// expect: stone: not silver: cannot translate 'zero' to C (called at 419_silver_messages.cpp:18)
int one() {
  return zero() + 1;
}

// Genom en annan funktion: anropet i den här funktionen som leder dit.
// rules: SLV-106
// expect: stone: not silver: cannot translate 'zero' to C (called at 419_silver_messages.cpp:26 through 'one')
int two() {
  int x = 1;
  return one() + x;
}
