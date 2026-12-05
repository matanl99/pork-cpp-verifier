// Förslag till korpus (FORSLAG_K6_TRADAR.md, förslag 3): utan trust-post ska
// skälet säga att trådar inte stöds, inte föreslå en trust-post. join_ref har
// två skäl efter ändringen: lambdan till std::thread::thread (STN-79) och
// anrop utan trust (STN-169). Skälet från STN-169 kommer först (förslag 3).
// Expect-raden kräver bara STN-169-texten, inte vilket anrop den gäller.
#include <thread>

// rules: STN-169
// expect: not-stone: threads are not supported (STN-169)
int join_ref() {
    int n = 0;
    std::thread t([&n] { ++n; });
    t.join();
    return n;
}
