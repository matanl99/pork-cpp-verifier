# Silver: från C++ till C för CBMC

Pork översätter varje Stone-funktion till C och låter en bevisare (CBMC som standard,
eller ESBMC) bevisa C-programmet. Clang har redan löst upp typer, överlagringar,
mallinstanser och implicita konverteringar, så översättningen kan arbeta på det typade
AST:t. Båda bevisarna får samma C-modell, med samma kontrakt och gränser.

## Översättningen (`adapters/clang/CTranslate.cpp`)

Översättningen utgår från clangs AST, inte från källtexten: typer, implicita
konverteringar och vilken överlagring som anropas är redan avgjorda. Det fungerar
eftersom Stone har begränsat språket till något som har en direkt motsvarighet i C.
Allt annat ger `cannot translate to C: ...`, aldrig en gissning.

| C++ | C |
|---|---|
| funktion, metod, template-instans | `f_<kvalificerat namn>_<hash av USR>`: unikt per överlagring/instans, samma i alla TU:er |
| värdestruct | `struct s_<namn>_<hash> { fält }`, deklarerad efter de typer den använder |
| `bool`, enum | `_Bool`, enumens underliggande heltalstyp |
| `std::optional<T>` (betrodd typ) | `struct { _Bool has; T v; }`, operationerna modelleras direkt (se nedan) |
| heltalskonvertering som kan tappa värdet (bara `--silver-strict`) | `pork_<från>_to_<till>_checked(x)`: assert att värdet ryms, sedan C-casten |
| strängliteral till betrodd `const char*`-parameter | C-literalen (oktala escapes); kontraktets parameter heter `const_char_ptr` |
| `const T&`-parameter | värde (Stone garanterar att inget annat ändrar objektet under anropet) |
| `T&`-parameter | `T *`, användningar blir `(*p)` |
| `std::span<const T>`-parameter | `struct { unsigned long size; const T *data; }`; från en vektor `{v.size, v.data}`, i harnessen en egen array med N element och `size <= N`; `s[i]`/`front`/`back` kontrollerar indexet |
| `this` | `self`: värde i const-metoder, pekare annars; `n` blir `self.n` / `self->n` |
| lokal referens till en väg | pekare; till en temporär: vanlig lokal |
| implicita konverteringar (`CK_IntegralCast` m.fl.) | uttryckliga C-casts, så befordran och aritmetik blir som i C++ |
| flyttal → heltal | hjälpfunktion som kontrollerar att värdet ryms (annars UB) |
| `{a.x + b.x, ...}` | `(struct T){...}`; fältinitierare (`float x{0.0F}`) är redan ifyllda av clang |
| `constexpr`, enum-värden | literaler, uträknade av clang |
| anrop till analyserad funktion | dess C-namn |
| anrop till betrodd funktion | kontrakt: `std::hypot(float, float)` → `std__hypot__float__float` (`contracts/std.c`) |
| `PORK_PRE(c)` | `__CPROVER_assert(c, "precondition of 'f'")`; i `f__entry` i stället `__CPROVER_assume(c)` |
| varje sats | föregås av `#line N "fil.cpp"`, så fynden pekar in i C++-källan |

Varje funktion skrivs ut två gånger: den vanliga (förvillkoret kontrolleras vid varje
anrop) och `__entry` (förvillkoret antas), som bara anropas av harnessen:

```c
int __VERIFIER_nondet_pork_int(void);      // utan kropp = godtyckligt värde
float __VERIFIER_nondet_pork_float(void);
void pork_harness(void) {
  int pork_a0 = __VERIFIER_nondet_pork_int();
  float pork_a1 = __VERIFIER_nondet_pork_float();
  __CPROVER_assume(!__CPROVER_isnanf(pork_a1) && !__CPROVER_isinff(pork_a1));
  f_example_1234abcd__entry(pork_a0, pork_a1);
}
```

Indata kommer från funktioner utan kropp med prefixet `__VERIFIER_nondet_`. CBMC och
ESBMC ger ett eget godtyckligt värde per anrop, fast mellan läsningar, utan varningen
"no body", och programmet är väldefinierat C. Samma gäller objekten bakom
kontextreferenser, de nya värdena efter ett anrop och resultatet av ett anrop som
ersätts av sitt kontrakt.

Exempel (`corpus/20_silver.cpp`, `#line` borttagna):

```cpp
struct Counter { int n;
  void inc_pre() { PORK_PRE(n < 1000); n = n + 1; }
  int get() const { return n; } };
int count_twice(int start) { PORK_PRE(start >= 0 && start < 100);
  Counter c{start}; c.inc_pre(); c.inc_pre(); return c.get(); }
```
```c
struct s_Counter_22d84325 { int n; };
void f_Counter__inc_pre_8cab4bda(struct s_Counter_22d84325 *self) {
  __CPROVER_assert((self->n < 1000), "precondition of 'Counter::inc_pre'");
  (self->n = (self->n + 1)); }
int f_Counter__get_6a9ff3f3(struct s_Counter_22d84325 self) { return self.n; }
int f_count_twice_9e792503__entry(int start) {
  __CPROVER_assume(((start >= 0) && (start < 100)));
  struct s_Counter_22d84325 c = (struct s_Counter_22d84325){start};
  f_Counter__inc_pre_8cab4bda(&c); f_Counter__inc_pre_8cab4bda(&c);
  return f_Counter__get_6a9ff3f3(c); }
```

Kärnan (`core/Silver.cpp`) sätter ihop programmet för en funktion: typerna en gång
var, alla prototyper, definitionerna för allt som anropas transitivt och sist rotens
`__entry` med harness. `adapters/cbmc/` kör `cbmc` som process och läser `--json-ui`.
`--keep-c <katalog>` sparar programmen.

Kvar att mappa tillbaka: uttryckstexten i CBMC:s meddelanden är C (`self->n + 1`).

## `std::optional<T>`

Betrodd typ (`type std::optional` och `std::optional::*` i trust-filen). Operationerna
översätts till en egen modell i stället för att analyseras; den modellen är en del av
det som är betrott och redovisas som `assuming std::optional::...`:

| C++ | C |
|---|---|
| `std::optional<T> o;`, `std::nullopt`, `{}` | `{0}` (has = 0) |
| `std::optional<T> o = x;`, `return x;` | `{1, x}` |
| `o = x`, `o = std::nullopt`, `o.reset()` | tilldelning av `{1, x}` / `{0}` |
| `if (o)`, `o.has_value()` | `o.has` |
| `*o`, `o.value()` | `o.v` efter `assert(o.has)` ("precondition of 'std::optional::operator*'") |
| `o.value_or(d)` | `o.has ? o.v : d` |

## `std::vector<T>`

Betrodd typ (`type std::vector`, `type std::allocator`, `std::vector::*`). Modellen är
begränsad: `struct { unsigned long size; T data[N + G]; }` med N = `--vector-bound`
(standard 16) och G = `--vector-growth` (standard 8, SLV-85). Harnessen antar
`size <= N` för indata, och ett bevis redovisas som `assuming std::vector size <= N`.
Antagandena läggs bara på fält som programmet kan läsa (SLV-98, P-22): en getter som
bara läser `version` får inga antaganden om klassens vektorer, och en vektor vars element
inte läses får bara `size <= N`.
Funktionen får växa en vektor till N + G element; mer är ett fynd. Det är samma
slags gräns som `--unwind`, som bör vara minst N + G när loopar går över en vektor
som har vuxit.

| C++ | C |
|---|---|
| `std::vector<T> v{}`, kopiering, `v = w` | `{0}`, struct-kopia, tilldelning |
| `v.size()`, `v.empty()` | `v.size`, `v.size == 0` |
| `v[i]`, `v.at(i)` | `v.data[i]` efter `assert(i < v.size)` |
| `v.front()`, `v.back()` | `v.data[0]` / `v.data[v.size - 1]` efter `assert(v.size > 0)` |
| `v.push_back(x)` | `assert(v.size < N)` ("may grow beyond N elements"), sedan `data[size++] = x` |
| `v.pop_back()`, `v.clear()` | `assert(v.size > 0)` och `size - 1`; `size = 0` |
| `v.assign(n, x)` | `assert(n <= N)` ("may grow beyond N elements"), sedan hjälparen `<typ>__assign`: `data[0..n) = x`, `size = n`. Bara antal + värde, inte iteratorer/initieringslista |
| `v.resize(n)`, `v.resize(n, x)` | `assert(n <= N)`, sedan hjälparen `<typ>__resize`: `data[size..n) = x`, `size = n` (krympning ändrar bara `size`). Utan `x` värdeinitieras elementet: fältinitierare, annars noll (`valueInit`) |
| `Player& p = v[i];` | `assert(i < v.size); struct Player *p = &v.data[i];` |

Lokala referenser till element (även `*o` i en optional) blir pekare. Stones lånregler
garanterar att vektorn inte ändras medan referensen lever, så pekaren är giltig.

`std::string` översätts som en `std::vector<char>` med samma gräns (se
[den svenska referensen](reference.sv.md#stdstring)), och `std::variant` beskrivs [nedan](#stdvariant-get_if-och-lambdor).
Av standardbibliotekets typer översätts bara `std::optional`, `std::vector`, `std::string`,
`std::variant`, `std::span<const T>`, `std::string_view` ([nedan](#stdstring_view-slv-45)) och `std::array`
([nedan](#ägda-arrayer-slv-44)). Andra
betrodda typer (t.ex. `std::map`, `std::unique_ptr`) ger "trusted type ... is not supported yet".

## Ägda arrayer (SLV-44)

En ägd array `T[N]` (STN-75) blir `struct pork_arr_<T>_<N>ul { T v[N]; }`, samma struct som
span-datan i testramen. Den är då ett värde som i C++: en struct med ett arrayfält kopieras
med det, och en array kan vara fält, parameter och indata från en nondet-funktion (C kan inte
returnera en naken array). Ingen gräns behövs, storleken står i typen.

| C++ | C |
|---|---|
| `const int (&a)[4]` | `struct pork_arr_int_4ul a` (ett värde, som andra `const T&`) |
| `int (&a)[3]` | `struct pork_arr_int_3ul *a` |
| `struct Board { int cells[9]; }` | fältet `struct pork_arr_int_9ul cells` |
| `a[i]`, `m[r][c]` | `a.v[({ T pork_ix = i; assert(0 <= pork_ix < N); pork_ix; })]` |

Kontrollen är egen, i en GNU statement expression vid användningen (som `checkedConversion`):
genom en pekarparameter vet bevisaren inte N, fyndet får indexeringens rad, och ESBMC ger samma
dom (med sin egen text, "array bounds violated", som kommer först). cbmc:s `--pointer-check` ser
samma läsning, därav "(+1 more)". Indata är giltiga element (ändliga flyttal, enums inom sitt
intervall, `assumeValid` i en loop). Ett `const` på en array sitter på elementtypen, så målet
för en referens prövas med `isConstant(ctx)`, inte `isConstQualified()`.

Initierare: `{1, 2}` för `int[3]` blir `(struct pork_arr_int_3ul){{1, 2}}`. Saknade element tas
från `array_filler`; är fyllnaden värdeinitiering räcker C:s egen nollfyllnad, annars (ett
element med fältinitierare) skrivs varje element ut. `D d[3];` med implicit
standardkonstruktor ger `defaultValue` per element. En konstant tabell (`static const int
t[4] = {...}`, också statisk lokal) är sitt värde (`APValue` som array eller struct) vid varje
användning; deklarationen skrivs inte ut. Korpusfallen har `assert` på värdena, så beviset
kontrollerar också att C-modellen har rätt innehåll (en `assert` direkt efter `PORK_PRE` är ett
förvillkor, så de står efter en sats).

Range-for över en ägd array (`rangeFor`) blir en indexloop till N ur typen, utan
`--vector-bound`: `for (int x : a)` ger `x = a.v[x__i]`, `for (int& x : a)` en pekare till
elementet. Det gäller variabler, parametrar, fält (också `cells` i en metod), konstanta tabeller
och raderna i en nästlad array (`for (const auto& row : m) for (int x : row)`).

Beroendeoraklet (`--flow-oracle`) delar en array i löv `a[*]` med "för alla k < N", som en
sekvens, så att namnen är flödets (`tests/data/flow/13_arrays.cpp`).

Lokala referenser till element (`int& r = a[i]`) blir pekare, med kontrollen i indexet
(`elementAddress`). ESBMC rapporterar då adressberäkningen ("pointer arithmetic out of bounds").

**`std::array<T, N>`** (N > 0, `ownedArray`) är samma struct som `T[N]`, så indata, kopior,
fält, antaganden, beroendeoraklet och range-for är desamma. Initieraren `std::array<int, 3>{1, 2}`
är en yttre lista med en inre `int[3]`-lista (fältet `_M_elems`): den inre är structen. En
konstant tabell (`static constexpr std::array`) är dess enda fält. Metoderna (`arrayCall`):

| C++ | C |
|---|---|
| `a[i]`, `a.at(i)` | `a.v[i]` med kontrollen `i < N` ("precondition of 'std::array::operator[]': index < size()") |
| `a.front()`, `a.back()` | `a.v[0]`, `a.v[N - 1]` |
| `a.size()`, `a.max_size()`, `a.empty()` | `N`, `N`, `0` |
| `a.fill(x)` | en loop över `v[0..N)` |

Modellen redovisas som antagandena om `std::array` ur trust-filen, som för `std::vector`.
Korpus 140.

Inte än: element som byggs av en egen konstruktor, `std::array<T, 0>`, iteratorer och `data()`,
och fria funktioner (`==`, `std::get`, `std::swap`: "no contract for ..."). Korpus 139.

## `std::string_view` (SLV-45)

Betrodd typ (`type std::basic_string_view`, `std::basic_string_view::*`). En vy är
`struct { unsigned long size; const char *data; }` som pekar in i källan, som
`std::span<const char>`. En vy från testramen får en egen array med N tecken och
antagandet `std::string_view size <= N`.

| C++ | C |
|---|---|
| `std::string_view v = s;` (s en väg) | `{s.size, s.data}` |
| `"abc"` som vy | `{3, pork_lit_<hash>_3}`, en statisk array; längre än N är ett fynd |
| `v.size()`, `v.length()`, `v.empty()`, `v == w` | `v.size`, `v.size == 0`, `<typ>__eq(v, w)` |
| `v[i]`, `v.front()`, `v.back()` | `v.data[i]` efter `assert(i < v.size)` / `assert(v.size > 0)` |
| `v.substr(pos, n)` | `assert(pos <= v.size)` (kastar annars), `{min(n, size - pos), data + pos}` |
| `v.remove_prefix(n)`, `v.remove_suffix(n)` | `assert(n <= v.size)`, sedan `data += n`/`size -= n` |
| `for (char c : v)` | som för en vektor, `i < v.size && i < N` |
| `std::string(v)` | tecknen kopieras, `assert(v.size <= N)` |

Källan ska ha samma lagring i C som i C++. En `const std::string&`-parameter och `*this`
i en const-metod är värden (kopior) i C, så en vy in i dem pekade på kopian och dinglade
när funktionen returnerade: de avböjs ("std::string_view into a const std::string&
parameter"). Lånen själva kontrolleras av Stone (STN-62); att ett element skrivs medan en
vy lever (`o[0] = 'X'`) syns i vyn, i C som i C++. Korpus 142.

Inte än: vyer in i `const std::string&`-parametrar (kräver att parametern blir en pekare
i C), `find`, `starts_with`, `compare`, `data()`, och jämförelser mellan `std::string` och vy.

## ESBMC som bevisare

[ESBMC](https://github.com/esbmc/esbmc) används med `--silver-prover=esbmc`
(`adapters/esbmc/EsbmcProver`). Adaptern får samma C-program och kontrakt som CBMC. En liten
header mappar `__CPROVER_assert`/`assume`/`isnan`/`isinf` till ESBMC:s motsvarigheter, och en
funktion utan kropp räknas alltid som ett fel (`no contract for ...`), som hos CBMC.
Standardlösaren är bitwuzla. Korpusen körs med båda bevisarna. Mätningar och detaljer står i
[den svenska referensen](reference.sv.md#bevisare---silver-proveresbmc). ESBMC:s C++-frontend används dessutom i ekvivalensprototypen
([equivalence.md](equivalence.md)).

## Eva, slumpkörning och nivåer (SLV-87, SLV-88, SLV-89)

Tre tillval, alla av som förval:

- `--silver-eva`: Frama-C/Eva (abstrakt tolkning) prövar program utan loopar
  först. Eva kan bara säga ja; larm blir aldrig fynd, det som inte bevisas går
  till cbmc/ESBMC. `--silver-eva-order=first|after|race` (förval first),
  `--silver-eva-timeout`, `--silver-eva-precision`. Kräver `frama-c` på PATH.
  Frama-C tar bort ett uttryck utan sidoeffekt innan Eva ser det, så ett värde
  som kastas (`(void)(w * h);`, en utskrift, vänsterledet i `a, b`) översätts som
  initierare till en lokal (SLV-108, korpus 422): annars gav Eva silver trots
  spill eller division med noll i det.
- `--silver-fuzz-reach`: nåbarhetsprogrammen (SLV-52) kompileras med `cc` och
  körs med slumpindata (fast frö). Når körningarna alla markörer är det svaret,
  annars går programmet till bevisaren. Kan aldrig visa att något inte nås.
- `--silver-effort=quick|normal|thorough`: tidsgräns 10, 30 eller 120 s, Eva
  först (5 s) och slumpkörning när verktygen finns. Utan flaggan är nivån quick
  (SLV-89). En flagga som anges uttryckligen vinner. Ändrar aldrig `--unwind`
  eller vektorgränserna, och cachen delas mellan nivåerna. Rapporten slutar med
  funktionerna som inte fick något svar inom gränserna.
- `--silver-function=<namn>` (SLV-100): bevisaren körs bara för funktionen
  (alla överlagringar och mallinstanser) och det dess bevis bygger på; övriga
  får sitt sparade svar eller "not proved in this run".

## Åtkomst via accessorer, range-for, standardkonstruktor

| C++ | C |
|---|---|
| `v[i]` (väg) | `(*(__CPROVER_assert(i < v.size, ...), &v.data[i]))` (ett lvalue: går att skriva till) |
| `*o`, `o.value()` (väg) | `(*(__CPROVER_assert(o.has, ...), &o.v))` |
| `o->f` | `(*(__CPROVER_assert(o.has, "...operator->..."), &o.v)).f` |
| `o = p` (optional = optional) | `o = p` |
| `for (T& x : v) body` | `for (x__i = 0; x__i < v.size; x__i++) { T *x = &v.data[x__i]; body }` |
| `for (T x : v) body` | samma, med `T x = v.data[x__i];` |
| `(void)f(x)` | `((void)f(x))` |
| `World w;` (implicit konstruktor) | `(struct World){fältinitierare..., {0} för optional/vector}` |

Stone garanterar att `v` inte ändras i loopen (lånet), så `v.size` är fast.

## Anrop mellan TU:er

En egen funktion som bara är deklarerad i TU:n anropas med sitt vanliga C-namn
(`f_<namn>_<hash av USR>`), som är detsamma i alla TU:er. `core/Silver.cpp` tar
med översättningen från den TU där den är definierad. Finns ingen (betrodd via
trust-filen, eller saknas helt) blir namnet `#define`:at till kontraktet.

## std::variant, get_if och lambdor

| C++ | C |
|---|---|
| `std::variant<A, B>` | `struct { unsigned long index; union { A a0; B a1; } u; }` |
| `v.index()`, `holds_alternative<B>(v)` | `v.index`, `(v.index == 1ul)` |
| `std::get<B>(v)` | `(*(__CPROVER_assert(v.index == 1ul, ...), &v.u.a1))` |
| `Command c = PassTo{...}` | `(struct ...){1ul, {.a1 = ...}}` |
| `const B* p = std::get_if<B>(&v)` | `const B *p = v.index == 1ul ? &v.u.a1 : 0;` (`--pointer-check`) |
| `auto f = [&x, y](int a) {...}` | `static R f__l0(X *x, Y y, int a) {...}`; kopian av `y` tas vid skapandet |
| `std::visit(f, v)` | `(v.index == 0ul ? f__l0(..., v.u.a0) : f__l1(..., v.u.a1))` |

I harnessen antas `index` < antalet alternativ, och bara det aktiva alternativet antas giltigt.
