/* Sökning och jämförelse för std::string och std::string_view i Silver.
 *
 * pork lägger in den här texten ordagrant i C-programmet när en funktion
 * använder någon av medlemmarna (CTranslate, `kPorkStringC`), så svaren i
 * cachen hör till exakt den här versionen. Samma fil kompileras som C++ i
 * tests/unit/PorkStringTest.cpp, som jämför varje funktion med libstdc++ för
 * alla strängar upp till en viss längd.
 *
 * Båda typerna är (data, size) i modellen: en sträng {size, data[N]}, en vy
 * {size, const char* data}. Funktionerna läser bara [data, data + size) och
 * har inga förvillkor; kontrollerna (pos <= size() för substr m.fl.) står
 * vid anropet med C++-raden.
 *
 * Tecken jämförs som unsigned char: [char.traits.specializations.char],
 * lt och compare för char beter sig som för unsigned char. */
#ifndef PORK_STRING_H
#define PORK_STRING_H

#define PORK_NPOS ((unsigned long)-1)

/* find(c, pos) [string.find]: minsta i >= pos med d[i] == c. */
static unsigned long pork_s_find_char(const char* d, unsigned long n, char c, unsigned long pos) {
  for (unsigned long i = pos; i < n; ++i)
    if (d[i] == c) return i;
  return PORK_NPOS;
}

/* Är [d + i, d + i + m) lika med [s, s + m)? Förutsätter i + m <= n. */
static int pork_s_match(const char* d, unsigned long i, const char* s, unsigned long m) {
  for (unsigned long k = 0; k < m; ++k)
    if (d[i + k] != s[k]) return 0;
  return 1;
}

/* find(s, pos): minsta i >= pos med i + m <= n och d[i, i + m) == s. En tom
 * s hittas vid pos om pos <= n. */
static unsigned long pork_s_find(const char* d, unsigned long n, const char* s, unsigned long m, unsigned long pos) {
  if (m > n || pos > n - m) return PORK_NPOS;
  for (unsigned long i = pos; i + m <= n; ++i)
    if (pork_s_match(d, i, s, m)) return i;
  return PORK_NPOS;
}

/* rfind(c, pos): största i <= pos med i < n och d[i] == c. */
static unsigned long pork_s_rfind_char(const char* d, unsigned long n, char c, unsigned long pos) {
  if (n == 0) return PORK_NPOS;
  unsigned long i = pos < n - 1 ? pos : n - 1;
  for (;;) {
    if (d[i] == c) return i;
    if (i == 0) return PORK_NPOS;
    --i;
  }
}

/* rfind(s, pos): största i <= pos med i + m <= n och d[i, i + m) == s. */
static unsigned long pork_s_rfind(const char* d, unsigned long n, const char* s, unsigned long m, unsigned long pos) {
  if (m > n) return PORK_NPOS;
  unsigned long i = pos < n - m ? pos : n - m;
  for (;;) {
    if (pork_s_match(d, i, s, m)) return i;
    if (i == 0) return PORK_NPOS;
    --i;
  }
}

/* Is c one of set[0, m)? */
static int pork_s_in_set(char c, const char* set, unsigned long m) {
  for (unsigned long k = 0; k < m; ++k)
    if (set[k] == c) return 1;
  return 0;
}

/* find_first_of / find_first_not_of(set, pos) [string.find]: the least
 * i >= pos with i < n whose d[i] is (not) in set. An empty set: first_of
 * finds nothing, first_not_of finds pos if pos < n. */
static unsigned long pork_s_find_first_in(const char* d, unsigned long n, const char* set, unsigned long m,
                                          unsigned long pos, int want) {
  for (unsigned long i = pos; i < n; ++i)
    if (pork_s_in_set(d[i], set, m) == want) return i;
  return PORK_NPOS;
}

/* find_last_of / find_last_not_of(set, pos): the greatest i <= pos with
 * i < n whose d[i] is (not) in set; the search starts at min(pos, n - 1).
 * An empty string finds nothing. */
static unsigned long pork_s_find_last_in(const char* d, unsigned long n, const char* set, unsigned long m,
                                         unsigned long pos, int want) {
  if (n == 0) return PORK_NPOS;
  unsigned long i = pos < n - 1 ? pos : n - 1;
  for (;;) {
    if (pork_s_in_set(d[i], set, m) == want) return i;
    if (i == 0) return PORK_NPOS;
    --i;
  }
}

/* Lexikografisk ordning ([string.compare], [string.view.ops]): < 0, 0 eller > 0.
 * Bara tecknet används (relationsoperatorerna); compare() och <=> har ett
 * ospecificerat belopp och översätts inte med den här funktionen. */
static int pork_s_compare(const char* a, unsigned long n, const char* b, unsigned long m) {
  unsigned long k = n < m ? n : m;
  for (unsigned long i = 0; i < k; ++i) {
    unsigned char x = (unsigned char)a[i];
    unsigned char y = (unsigned char)b[i];
    if (x != y) return x < y ? -1 : 1;
  }
  return n < m ? -1 : n > m ? 1 : 0;
}

/* starts_with(s), ends_with(s) [string.starts.with], [string.ends.with]. */
static int pork_s_starts_with(const char* d, unsigned long n, const char* s, unsigned long m) {
  return m <= n && pork_s_match(d, 0, s, m);
}

static int pork_s_ends_with(const char* d, unsigned long n, const char* s, unsigned long m) {
  return m <= n && pork_s_match(d, n - m, s, m);
}

#endif
