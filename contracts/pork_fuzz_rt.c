/* Körmiljö för slumpkörning av porks nåbarhetsprogram (se pork_fuzz.h).
 *
 *   ./prog RUNS SEED TOTAL [SECONDS [HANGS]]
 *
 * Kör pork_harness() upp till RUNS gånger med slumpindata från fröet SEED och
 * slutar när TOTAL olika markörer har nåtts, efter SECONDS sekunder (0 = ingen
 * gräns) eller efter HANGS körningar som hängt sig (förval 20; 0 = ingen
 * gräns). En funktion som hänger sig gång på gång faller ändå på beviset
 * (SLV-16), och varje hängning kostar hela körningens tidsgräns. Varje körning har en egen
 * tidsgräns (20 ms) och fångar krascher (SIGSEGV m.fl.), så att en körning
 * som hänger sig eller kraschar bara blir en körning utan nya markörer.
 * Skriver på stdout:
 *   runs N rejected N crashed N hung N
 *   reached <körning> <markörtext>     (en rad per markör, första gången)
 */
#include <setjmp.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/time.h>
#include <unistd.h>

void pork_harness(void);

static sigjmp_buf restart;
static volatile sig_atomic_t inRun = 0;
static unsigned long run = 0, rejected = 0, crashed = 0, hung = 0;

/* xorshift64* */
static uint64_t state = 88172645463325252ull;
static uint64_t next(void) {
  state ^= state >> 12;
  state ^= state << 25;
  state ^= state >> 27;
  return state * 2685821657736338717ull;
}

/* Andelen nollbytes växlar mellan körningarna: storlekar i testramen måste
 * vara små (assume size <= N), och strukturer med många storleksfält klarar
 * sig bara om nästan alla bytes är noll. */
static unsigned zeroPermille = 900;

/* Each run uses zeros, sparse bytes, small size fields or pairs of
 * small signed integers in the same eight bytes (SLV-88). */
static unsigned wordMode = 0;
static int allZero = 0;

void pork_fz_fill(void* p, unsigned long n) {
  unsigned char* b = (unsigned char*)p;
  if (allZero) {
    memset(b, 0, n);
    return;
  }
  if (wordMode) {
    for (unsigned long i = 0; i < n; i += 8) {
      uint64_t v = next() % 2 ? next() % 65 : 0;
      if (wordMode == 4) {
        /* Adjacent ints can differ in sign. A zero high half still
         * allows small sizes in the same input. */
        static const int32_t values[] = {0, 1, -1, 2};
        uint32_t lo = (uint32_t)values[v % 4];
        uint32_t hi = (uint32_t)values[v / 4 % 4];
        v = ((uint64_t)hi << 32) | lo;
      }
      unsigned long k = n - i < 8 ? n - i : 8;
      memcpy(b + i, &v, k);  /* little-endian: värdet i den låga delen */
    }
    return;
  }
  for (unsigned long i = 0; i < n; ++i) {
    unsigned r = (unsigned)(next() % 1000);
    if (r < zeroPermille)
      b[i] = 0;
    else if (r < zeroPermille + (1000 - zeroPermille) / 4)
      b[i] = 0xff;
    else
      b[i] = (unsigned char)next();
  }
}

double pork_fz_double(void) {
  static const double pick[] = {0.0, 1.0, -1.0, 0.5, -0.5, 2.0, 1e-9, 1e9, -1e9, 3.14159};
  switch (next() % 3) {
    case 0: return pick[next() % (sizeof pick / sizeof pick[0])];
    case 1: return ((double)(int64_t)(next() % 2001) - 1000.0) / 8.0;
    default: {
      double d;
      uint64_t u = next();
      memcpy(&d, &u, sizeof d);
      return d;
    }
  }
}

#define MAXMARK 4096
static const char* marks[MAXMARK];
static unsigned long markRun[MAXMARK];
static unsigned nmarks = 0;

void pork_fz_assert(int c, const char* msg) {
  if (c || strncmp(msg, "pork: reached ", 14) != 0) return;
  for (unsigned i = 0; i < nmarks; ++i)
    if (marks[i] == msg || strcmp(marks[i], msg) == 0) return;
  if (nmarks < MAXMARK) {
    marks[nmarks] = msg;
    markRun[nmarks] = run;
    ++nmarks;
  }
}

void pork_fz_reject(void) {
  ++rejected;
  siglongjmp(restart, 1);
}

static void onSignal(int sig) {
  if (!inRun) _exit(3);
  if (sig == SIGALRM)
    ++hung;
  else
    ++crashed;
  siglongjmp(restart, 2);
}

int main(int argc, char** argv) {
  /* Testramar med stora strukturer (~0,5 MB per värde) behöver
   * mer stack än 8 MB: höj gränsen och starta om programmet en gång. */
  struct rlimit st;
  if (getrlimit(RLIMIT_STACK, &st) == 0 && st.rlim_cur != RLIM_INFINITY && st.rlim_cur < (512ul << 20) &&
      getenv("PORK_FZ_STACK") == 0) {
    st.rlim_cur = st.rlim_max == RLIM_INFINITY || st.rlim_max > (512ul << 20) ? (512ul << 20) : st.rlim_max;
    if (setrlimit(RLIMIT_STACK, &st) == 0) {
      setenv("PORK_FZ_STACK", "1", 1);
      execv("/proc/self/exe", argv);
    }
  }
  unsigned long runs = argc > 1 ? strtoul(argv[1], 0, 10) : 10000;
  state ^= argc > 2 ? strtoull(argv[2], 0, 10) * 0x9E3779B97F4A7C15ull : 0;
  unsigned total = argc > 3 ? (unsigned)strtoul(argv[3], 0, 10) : MAXMARK;
  double budget = argc > 4 ? strtod(argv[4], 0) : 0;
  unsigned long maxHung = argc > 5 ? strtoul(argv[5], 0, 10) : 20;
  struct timeval start;
  gettimeofday(&start, 0);
  if (state == 0) state = 1;

  static char altstack[1 << 16];
  stack_t ss = {.ss_sp = altstack, .ss_size = sizeof altstack, .ss_flags = 0};
  sigaltstack(&ss, 0);
  struct sigaction sa;
  memset(&sa, 0, sizeof sa);
  sa.sa_handler = onSignal;
  sa.sa_flags = SA_ONSTACK | SA_NODEFER;
  int sigs[] = {SIGSEGV, SIGBUS, SIGFPE, SIGILL, SIGALRM, SIGABRT};
  for (unsigned i = 0; i < sizeof sigs / sizeof sigs[0]; ++i) sigaction(sigs[i], &sa, 0);

  static const unsigned densities[] = {500, 800, 900, 950, 990, 999};
  while (run < runs && nmarks < total && (maxHung == 0 || hung < maxHung)) {
    if (budget > 0) {
      struct timeval now;
      gettimeofday(&now, 0);
      if ((now.tv_sec - start.tv_sec) + (now.tv_usec - start.tv_usec) / 1e6 >= budget) break;
    }
    ++run;
    zeroPermille = densities[next() % (sizeof densities / sizeof densities[0])];
    unsigned mode = (unsigned)(next() % 12);
    allZero = mode == 0;
    wordMode = mode <= 4 ? mode : 0;
    if (sigsetjmp(restart, 1) == 0) {
      struct itimerval t = {{0, 0}, {0, 20000}};
      setitimer(ITIMER_REAL, &t, 0);
      inRun = 1;
      pork_harness();
    }
    inRun = 0;
    struct itimerval off = {{0, 0}, {0, 0}};
    setitimer(ITIMER_REAL, &off, 0);
  }
  printf("runs %lu rejected %lu crashed %lu hung %lu\n", run, rejected, crashed, hung);
  for (unsigned i = 0; i < nmarks; ++i) printf("reached %lu %s\n", markRun[i], marks[i]);
  return 0;
}

/* Kontraktens nondet-funktioner (pork_contracts.h). */
float nondet_float(void) { return (float)pork_fz_double(); }
double nondet_double(void) { return pork_fz_double(); }
int nondet_int(void) {
  int x;
  pork_fz_fill(&x, sizeof x);
  return x;
}
long nondet_long(void) {
  long x;
  pork_fz_fill(&x, sizeof x);
  return x;
}
unsigned long nondet_ulong(void) {
  unsigned long x;
  pork_fz_fill(&x, sizeof x);
  return x;
}
