// The divisor comes from the command line.
// flags: -DDEN=0

// never-silver: by_den(1) -- DEN is 0 in this build
int by_den(int x) { return x / DEN; }
