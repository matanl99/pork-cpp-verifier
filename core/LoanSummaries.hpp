#pragma once

#include <expected>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

namespace pork {

// Sammanfattningar av biblioteksfunktioner för lånemodellen (STN-62,
// docs/stone_model.md), som data: det vi litar på utan bevis om std, i en
// fil som går att granska mot standarden. Inbyggd: summaries/std.txt; mer
// eller ersättande regler med --summaries.
//
// En rad:  <kategori> <namn>... : <effekt> [modifierare...]
//
//   kategori  owner    metod på en std-typ som clang märker [[gsl::Owner]]
//                      (behållare, optional, variant, string)
//             pointer  metod på en std-typ märkt [[gsl::Pointer]] (iteratorer, vyer)
//             free     fri std-funktion, eller std::ranges-algoritm (niebloid)
//   namn      metodens namn (`find`, `operator[]`, `conversion` = operator bool
//             o.d., `<const>` = varje const-metod utan egen regel, `<ctor>` =
//             en konstruktor utan egen regel), eller
//             kvalificerat för en enskild mall: `std::map::operator[]`.
//             Parametrarnas form efter namnet, utan blanksteg:
//               (iterator)           en parameter, en iterator
//               (iterator,iterator)  två parametrar, båda iteratorer
//               (iterator,...)       första parametern är en iterator
//               (any)                exakt en parameter, av vilken typ som helst
//               (range,...)          första parametern är ett intervall (en
//                                    niebloid: std::ranges::copy(r, out))
//               (policy,...)         first an execution policy
//                                    (std::for_each(std::execution::par, ...))
//             Utan form: alla överlagringar utom intervallformer av niebloider.
//   effekt    default      ingen sammanfattning: den försiktiga standarden
//             reads        läser, skriver ingenting (inte heller genom lån)
//             access       som reads; resultatet lånar ägd lagring i objektet (eller arg0)
//             self         skriver objektets egen lagring (iterator++), inte genom dess lån
//             writeAccess  skriver objektet; resultatet lånar ägd lagring i det
//             identity     resultatet är argumentet självt (std::move)
//             insert       skriver objektet men befintliga element och iteratorer
//                          förblir giltiga (nodbaserade behållare); resultatet
//                          lånar ägd lagring i objektet
//   modifierare
//             position  första argumentet (en iterator) får peka in i objektet;
//                       med interval(0,j) också slutet j (STN-150)
//             range     alla iteratorargument får peka in i objektet
//             consumes  iteratorn i första argumentet blir ogiltig; tillåtet
//                       bara som `it = c.f(it)` (den skrivs över direkt)
//             forwards  en T&&-parameter (eller objektet i en &&-metod) skickas
//                       bara vidare: resultatet är en referens in i den, och
//                       inget tas i anropet. Flytten sker där resultatet
//                       används (och fångas där, P-d).
//             copies    ett argument som är en const T&-parameter får referera in
//                       i objektet: funktionen läser värdet innan den ändrar
//                       objektet (v.push_back(v[0]), [res.on.arguments] och
//                       LWG 526; inte assign(n, t), som har förvillkoret att t
//                       inte refererar in i a)
//             sameAs(i,j)  parameter j får vara samma iterator som parameter i
//                       (inte en annan position i samma objekt); godtas bara
//                       när pork ser samma uttryck ([alg.transform]: result
//                       får vara lika med first1 eller first2)
//             reach(k,i), reachBack(k,i), reachCount(k,n), reachOne(k),
//             reachAtMost(k,i)
//                       how far parameter k reaches: as the range i starts
//                       (on, or back from an end), as count n, or the one
//                       position (STN-191); reachAtMost: at most as the
//                       range i, a bound Stone does not check
//             reachSum(k,i,j), reachMin(k,i,j)
//                       as the ranges i and j start together, or as the
//                       shorter of them (STN-191)
//             positionIn(i,j)  (intervallform) parameter j är en position i
//                       intervallet i (ranges::partial_sort(r, middle))
//             beginOf(i,j)  (intervallform) parameter j får vara begin av
//                       intervallet i, skrivet som samma uttryck (r.begin())
//             resultIn(i)  resultatet är en position i det parameter i pekar
//                       in i, och lånar inget annat ([alg.remove], [alg.unique]:
//                       slutet på det nya intervallet). För iteratorer, och
//                       för std::from_chars_result/to_chars_result (ptr).
//             resultInEach  the result holds a position in each range, in
//                       the order of the arguments ([mismatch]: {first1 + n,
//                       first2 + n}; [algorithms.results]: in, in1, in2,
//                       out, out1, out2): with the effect access it borrows
//                       what every argument points into, not only the
//                       first; a std::pair or std::ranges::*_result result
//                       gets each range's loans in its own member
//             nonEmpty  objektet får inte vara tomt (std::unique_ptr::operator*, STN-89)
//             resultNonEmpty  resultatet är inte tomt (std::make_unique)
//             resultNullIfEmpty  resultatet är en nullpekare om objektet är tomt (get)
//             keepsElements  inga nya element och inga befintliga töms (erase, clear)
//             insertsArguments  nya element konstrueras ur argumenten, befintliga
//                       behålls (push_back); utan argument är det nya elementet tomt
//             pairArguments  (med insertsArguments) med exakt två argument efter
//                       en position, och inte piecewise_construct, konstrueras
//                       elementet som pair(a0, a1): a0 initierar first (nyckeln),
//                       a1 second. Ett argument lagrar inget lån i en del vars
//                       typ inte bär lån (STN-168, [pairs.pair])
//             nodeArguments  (with insertsArguments) the container is node based:
//                       the new node is built from the arguments before it is
//                       linked in, and an insertion invalidates no reference
//                       to an element ([associative.reqmts.general],
//                       [unord.req.general]). An argument that is only read
//                       (a const T& or a view whose loans only read) may
//                       therefore point into the container (STN-168)
//             swaps     de två operanderna byter innehåll (swap)
//             exchanges exchange(obj, v): v kopieras eller flyttas in i obj (obj får
//                       det v håller, inte ett lån av v), resultatet är det obj höll
//             copiesIn  argumenten kopieras eller flyttas in: det objektet når håller
//                       det de håller, inte lån av dem (*bi = x, STN-142)
//             keepsValues  befintliga element behåller sina värden; de kan
//                       flyttas till ny lagring men förstörs inte
//             invalidatesIterators  (med insert) iteratorer och andra lånebärande
//                       värden in i objektet blir ogiltiga; referenser och pekare
//                       till element (och det de äger) förblir giltiga (deque i
//                       ändarna, unordered-behållare vid rehash, STN-95)
//             resets    objektet får ett bestämt värde oavsett det tidigare, och
//                       anropet har inget förvillkor på det (clear: a.empty()
//                       efteråt; assign: argumentens innehåll). Ett flyttat
//                       objekt får användas igen (STN-101).
//             holdsWhole  resultatet håller referensargumenten själva, inte ägd
//                       lagring i dem: att skriva genom det kan ändra hela
//                       argumentet (back_inserter: push_back, STN-134)
//             fills     anropet tilldelar varje element i sitt intervall
//                       (interval(0,1), eller intervallet i första argumentet
//                       i en (range,...)-form) utan att läsa något av dem
//                       ([alg.fill]): en array som intervallet täcker helt
//                       är skriven efteråt (STN-17)
//             interval(i,j)  parameter i och j (räknat från 0, utan objektet)
//                       är ett intervall [first, last): båda pekar in i
//                       samma objekt och får överlappa. Andra iterator-
//                       argument som kan peka in i samma objekt avvisas
//                       om funktionen kan skriva genom dem. En fri
//                       std-funktion utan rad, med två eller fler iterator-
//                       eller pekarargument, avvisas (rollerna okända).
//
// En rad `calls <kvalificerat namn>...` (utan kolon och effekt) markerar
// std-funktioner som anropar sina anropbara argument innan de returnerar, i
// anroparens tråd och ett anrop i taget (STN-79). Bara de får en lambda som
// argument. En överlagring vars första parameter är en körpolicy är aldrig
// markerad (koden kontrollerar det, inte filen).
//
// Tomma rader och `#`-kommentarer ignoreras. Samma regel två gånger i en fil
// är ett fel; en senare fil ersätter en tidigare.
enum class LoanEffect { standard, reads, access, self, writeAccess, identity, insert };

// The effect a word of std.txt names ("default", "reads", ...), or nullopt.
std::optional<LoanEffect> loanEffectNamed(std::string_view word);

struct LoanRule {
  LoanEffect effect = LoanEffect::standard;
  bool position = false;
  bool range = false;
  bool consumes = false;
  bool forwards = false;
  std::string origin{};  // "std.txt:12", för felsökning
  // interval(i,j): parametrarna i och j är ett intervall [first, last) i
  // samma objekt (STN-77); i och j får överlappa varandra.
  std::vector<std::pair<unsigned, unsigned>> intervals{};
  bool copies = false;
  std::optional<unsigned> resultIn{};  // resultIn(i): resultatet pekar dit parameter i pekar
  bool resultInEach = false;  // resultInEach: the result holds a position in each range ([mismatch])
  // sameAs(i,j): parametern j får vara samma position som parametern i (inte
  // en annan i samma objekt): [alg.transform] result == first1.
  std::vector<std::pair<unsigned, unsigned>> sameAs{};
  // bothInput(i,j): parameters i and j are both only read through, and may
  // point anywhere into the same object ([alg.transform]: first1 and first2
  // of the binary form; only the result is written).
  std::vector<std::pair<unsigned, unsigned>> bothInput{};
  // positionIn(i,j): parameter j is a position in the range parameter i (a
  // range form: ranges::partial_sort(r, middle)). beginOf(i,j): parameter j
  // may be ranges::begin of the range parameter i, written as `r.begin()`,
  // `std::begin(r)` or `std::ranges::begin(r)` with r the same expression
  // ([alg.transform]: result may be equal to first1).
  std::vector<std::pair<unsigned, unsigned>> positionIn{};
  std::vector<std::pair<unsigned, unsigned>> beginOf{};
  // before(i,j): parametern j får peka in i samma objekt som parametern i om
  // den är en position före i (i = j + k, k > 0): [alg.copy] result inte i
  // [first, last). after(i,j): j efter i (i = j - k): [alg.copy]
  // copy_backward, result inte i (first, last].
  std::vector<std::pair<unsigned, unsigned>> before{};
  std::vector<std::pair<unsigned, unsigned>> after{};
  // STN-191, how far an iterator argument may reach: reach(k,i): parameter
  // k at most as many positions on as the range that parameter i starts
  // (interval(i,i+1), or a range argument), as copy's result
  // ([alg.copy]); reachBack(k,i): as many positions back, from the end k
  // (copy_backward); reachCount(k,n): at most parameter n positions on
  // (fill_n's first); reachOne(k): the one position k (iter_swap).
  std::vector<std::pair<unsigned, unsigned>> reach{};
  std::vector<std::pair<unsigned, unsigned>> reachBack{};
  std::vector<std::pair<unsigned, unsigned>> reachCount{};
  std::vector<unsigned> reachOne{};
  // reachAtMost(k,i): parameter k is written at most as many positions on
  // as the range i, as many as the elements kept (copy_if, remove_copy(_if),
  // unique_copy: [alg.copy], [alg.remove], [alg.unique]). An upper bound,
  // not a count: a destination shorter than the range is Silver's (STN-191).
  std::vector<std::pair<unsigned, unsigned>> reachAtMost{};
  // reachSum(k,i,j): parameter k at most as many positions on as the ranges
  // that parameters i and j start together ([alg.merge] merge, set_union,
  // set_symmetric_difference); reachMin(k,i,j): as the shorter of them
  // (set_intersection, the two-range std::ranges::transform).
  struct ReachTwo {
    unsigned k, i, j;
    bool operator==(const ReachTwo&) const = default;
  };
  std::vector<ReachTwo> reachSum{};
  std::vector<ReachTwo> reachMin{};
  // Tomhet (STN-89): objektet får inte vara tomt (`*p`), resultatet är inte tomt
  // (make_unique), resultatet är null om objektet är tomt (get), befintliga
  // element behålls (erase), nya element kommer ur argumenten (push_back).
  bool nonEmpty = false;
  bool resultNonEmpty = false;
  bool resultNullIfEmpty = false;
  bool keepsElements = false;
  bool insertsArguments = false;
  bool pairArguments = false;
  bool nodeArguments = false;
  bool swaps = false;
  bool exchanges = false;
  bool copiesIn = false;
  bool keepsValues = false;  // befintliga element behåller sina värden (kan flyttas till ny lagring)
  bool invalidatesIterators = false;  // med insert: bara referenser och pekare till element överlever (STN-95)
  bool resets = false;  // objektet får ett bestämt värde utan förvillkor (clear, STN-101)
  bool holdsWhole = false;  // resultatet håller referensargumenten själva (back_inserter, STN-134)
  bool fills = false;  // tilldelar varje element i intervallet utan att läsa det (std::fill)
};

class LoanSummaries {
 public:
  enum class Category { owner, pointer, free };
  // Parameterns slag i en form: en iterator (eller pekare), eller ett intervall
  // som argument till en niebloid (`std::ranges::copy(r, out)`: r har begin()).
  // any: only in a shape, matches every kind. policy: an execution policy
  // (std::execution::par), the first parameter of a parallel overload.
  enum class Param { other, iterator, range, any, policy };
  // Parameterform: de första parametrarna har slagen i `params`; utan `more`
  // har funktionen exakt så många parametrar. `name` utan form är {{}, true}.
  // `erase(iterator)` = {{iterator}, false}, `move(iterator,...)` =
  // {{iterator}, true}, `copy(range,...)` = {{range}, true}.
  struct Shape {
    std::vector<Param> params;
    bool more = true;
    auto operator<=>(const Shape&) const = default;
  };

  // Ett anrop: kategori, kvalificerat mallnamn (`std::map::insert`), namn
  // (`insert`), parametrarnas slag, const-metod.
  struct Query {
    Category category;
    std::string qualified;
    std::string name;
    std::vector<Param> params;
    bool isConst = false;
    bool isConstructor = false;
  };

  // Mest specifik först: kvalificerat namn före namn före `<const>`, och
  // inom dem en exakt form före en öppen, fler parametrar före färre, ingen
  // form sist. Ett anrop med ett intervall bland parametrarna träffar bara en
  // form som nämner `range`: intervallformen av en niebloid ärver aldrig
  // iteratorformens roller. nullopt: ingen regel (standarden).
  std::optional<LoanRule> find(const Query& q) const;

  // Läs regler ur text (`source` i felmeddelanden). Regler ersätter
  // tidigare med samma nyckel; dubbletter inom samma text är ett fel.
  std::expected<void, std::string> parse(std::string_view text, const std::string& source);

  std::size_t size() const { return rules_.size(); }

  // STN-79: funktionen (trustName) anropar sina anropbara argument nu.
  bool callsNow(const std::string& qualified) const { return calls_.contains(qualified); }
  // STN-177: the function orders by its comparator, which must be a
  // strict weak order ([alg.sorting]).
  bool ordersBy(const std::string& qualified) const { return orders_.contains(qualified); }
  // STN-189: the function's callable arguments shall not modify the elements
  // they are given (a predicate, transform's op, accumulate's binary_op).
  bool readsThrough(const std::string& qualified) const { return reads_.contains(qualified); }

 private:
  std::set<std::string> calls_;
  std::set<std::string> orders_;
  std::set<std::string> reads_;
  using Key = std::tuple<Category, std::string, Shape>;
  std::map<Key, LoanRule> rules_;
};

// Den inbyggda filen summaries/std.txt (inbyggd vid bygget).
std::string_view stdLoanSummariesText();

// Inbyggda regler plus eventuell egen fil.
std::expected<LoanSummaries, std::string> loadLoanSummaries(const std::string& extraFile = {});

}  // namespace pork
