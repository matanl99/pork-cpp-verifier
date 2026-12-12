#include <iostream>

void show_label(const char* label);

// rules: STN-170
// expect: stone: assuming output std::cout; requires C string 'label'
void show_label(const char* label) { std::cout << label << '\n'; }

// rules: STN-170
// expect: stone: assuming output std::cout; requires C string 'label'
void relay_label(const char* label) { show_label(label); }
