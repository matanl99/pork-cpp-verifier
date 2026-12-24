// A log that owns the text it is given a view into. Build and run:
//   c++ -std=c++23 run.cpp && ./a.out
//   c++ -std=c++23 -fsanitize=address run.cpp && ./a.out
#include <iostream>

#include "simple.cpp"

class Sneaky : public Log {
public:
    std::string buffer = "ok, this message is long enough to live on the heap";
    void write(std::string_view) override { buffer = "the log replaced the message with a longer one of its own"; }
};

int main() {
    Sneaky s;
    std::cout << "after:    " << after(s.buffer, s) << "\n";
    s.buffer = "ok, this message is long enough to live on the heap";
    std::cout << "before:   " << before(s.buffer, s) << "\n";
    s.buffer = "ok, this message is long enough to live on the heap";
    std::cout << "own_copy: " << own_copy(s.buffer, s) << "\n";
}
