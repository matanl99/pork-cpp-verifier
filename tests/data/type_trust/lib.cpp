// STN-4: `type X` i en trust-fil gäller bara biblioteks typer (i en
// systemheader). En post för en klass i projektet, eller för ett namn som
// inte finns, har ingen verkan och ger en varning utan plats.
#include <filesystem>

class MyClass {
 public:
  void* p = nullptr;  // inte int*: ett observerande pekarfält är ett lån (STN-172)
};

// Godtas: std::filesystem::path är ingen klassmall men ligger i en systemheader.
bool empty_path(const std::filesystem::path& p) { return p.empty(); }

// Underkänns trots posten `type MyClass`: posten har ingen verkan.
int read(const MyClass& m) { return m.p == nullptr ? 0 : 1; }
