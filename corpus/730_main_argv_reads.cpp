// STN-187: argv[k] read after a guard on argc. `if (argc < 3) return 2;`
// leaves argc >= 3, so argv[1] and argv[2] are null-terminated strings
// ([basic.start.main]/2). Each is handed to a std constructor that copies
// the text (std::string, std::ifstream), so no loan of argv remains.
// std-trust: builtin
#include <fstream>
#include <string>

// rules: STN-187
// expect: stone: assuming input argv
int main(int argc, char** argv) {
  if (argc < 3) {
    return 2;
  }
  std::ifstream data(argv[1], std::ios::binary);
  std::string name(argv[2]);
  int n = std::stoi(argv[2]);
  return data.is_open() && !name.empty() && n > 0 ? 0 : 1;
}
