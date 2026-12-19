// A program that sees only the declaration and the library's receipt.
int negative_one();
int twelve() { return 12 / (1 - negative_one()); }
