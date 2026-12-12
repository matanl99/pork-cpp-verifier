// En lång kedja `out << a << b << ...`: objektet i varje led är föregående
// anrop. Lånemodellen frågar efter samma ställen genom flera operander, och
// utan att ta bort dubbletterna växte svaret tiofalt per led (kedjan nedan tog
// då längre tid än universums ålder).
// Sedan STN-170 är en std::ostream&-parameter en utström: `show` godtas och
// `labels` avvisas för `const char*`-elementen. Lånemodellen körs i båda.
#include <ostream>

// rules: STN-170
// expect: stone: assuming output std::ostream&
void show(std::ostream& out, int a, int b) {
  out << a << ':' << b << ':' << a << ':' << b << ':' << a << ':' << b << ':' << a << ':' << b << ':' << a << ':'
      << b << ':' << a << ':' << b << ':' << a << ':' << b << ':' << a << ':' << b << ':' << a << ':' << b << '\n';
}

// rules: STN-170
// a `const char (&)[N]` parameter is a C string that every caller gives.
// expect: stone: assuming output std::ostream&; requires C string 'name'
void labels(std::ostream& out, const char (&name)[4]) {
  out << name << '=' << name << ',' << name << '=' << name << ',' << name << '=' << name << ',' << name << '='
      << name << ',' << name << '=' << name << ',' << name << '=' << name << ',' << name << '=' << name << '\n';
}
