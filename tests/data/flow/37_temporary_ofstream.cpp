#include <fstream>

// Only the file sees the payload. The returned value is independent.
// flow: return <- keep
int log_record(int number, int keep) {
  std::ofstream("sample.log") << "record " << number << '\n';
  return keep;
}

// flow: (none)
void byte(char c) {
  std::ofstream{"sample.log"}.put(c);
}
