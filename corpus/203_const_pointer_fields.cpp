// Pekarfält i ett const-objekt (STN-123): `b.storage` med `const Box& b` har
// typen `int* const`. Pekaren är const, inte det den pekar på, så const är
// grunt. Pekarvärdet får bara användas läsande: avrefererat och läst,
// jämfört, testat eller som `const T*`. (Ett ägande fält som en const-metod
// skriver genom är inget ägande fält, STN-106.) Inga körningar: en skrivning
// genom const bryter G4, inget sanitizern ser.
// Hittat vid en genomgång av en äldre granskning (testsamlingen, stn_4).
template <class T>
struct Box {
  int* storage;
};

void sink(int* p);

// rules: STN-4, STN-123
// expect: not-stone: write access through pointer field 'storage' of a const object
int poke(const Box<int>& b) {
  *b.storage = 1;
  return 0;
}

// rules: STN-4, STN-123
// expect: not-stone: write access through pointer field 'storage' of a const object
int through_const_local(const Box<int>& b) {
  int* const q = b.storage;
  *q = 4;
  return 0;
}

// rules: STN-4, STN-123
// expect: not-stone: write access through pointer field 'storage' of a const object
int pass_on(const Box<int>& b) {
  sink(b.storage);
  return 0;
}

// --- Godkänns ---

// rules: STN-4, STN-123
// expect: stone: assuming type Box; requires non-empty 'b.storage'
int read(const Box<int>& b) {
  return *b.storage;
}

// rules: STN-4, STN-123
// expect: stone: assuming type Box; requires non-empty 'b.storage'
int to_const_pointer(const Box<int>& b) {
  const int* q = b.storage;
  return *q;
}

// rules: STN-4, STN-123
// expect: stone: assuming type Box
int check(const Box<int>& b) {
  return b.storage != nullptr ? 1 : 0;
}

// rules: STN-4
// expect: stone: assuming type Box; requires non-empty 'b.storage'
int write_nonconst(Box<int>& b) {
  *b.storage = 5;
  return 0;
}
