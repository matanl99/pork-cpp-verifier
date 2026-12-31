# Local ownership model (STN-244)

An allocation site identifies source text. A lifetime begins only on successful
completion of a new-expression. Give each such event a fresh identity, even if
the allocator reused the address. Track the sole responsible place separately
from the STN-62 loans that refer to that identity. Ordinary pointer assignment
cannot copy responsibility.

| Event | Required incoming state | Outgoing state |
|---|---|---|
| allocate and initialize | empty slot | owner of fresh i |
| constructor throws | no completed acquisition | unchanged after language cleanup |
| copy pointer or bind reference | live i | loan of i, owner unchanged |
| read through loan | same live i | unchanged |
| delete | original owner of live i, no later loan use | retired i, slot consumed |
| return, fallthrough or propagation | no untransferred live owner | exit |
| join | all reachable predecessors | union of alternatives |

Consumed differs from null. Deleting a consumed pointer is invalid. If even one
incoming alternative violates a requirement, reject. Preserve correlations by
checking alternatives separately or reject conservatively. Never drop an
obligation at a join. A return has no edge to the next statement.

## Traces

* Two iterations at site S create i1, release i1, create i2, release i2.
  A saved loan of i1 never permits reading i2. A finite implementation may
  require all owners and loans from S dead on every back edge. Reject loops
  until that condition can be checked.
* One arm releases i, the other keeps i. At the join a return leaks on the
  second arm and another delete repeats release on the first. Releasing and
  returning inside the first arm permits the second arm to clean up separately.
* Allocation failure or a throwing constructor before acquisition leaves no
  local obligation for that new-expression. Earlier live owners still need
  cleanup. A throw after acquisition needs a handler or automatic cleanup.
  Reject unmodelled exceptional edges.

## Boundaries

Keep STN-106 field recognition separate. Do not mark arbitrary expressions as
sanctioned field operations. Retain STN-185 and normal call checks. Initially
exclude calls, escapes, owner overwrites, pointer arithmetic, control transfers
outside the structured subset and forms without an exact lifetime identity.
No unknown operation may silently preserve a live owner. The first implementation
can use one fresh slot per function because it excludes loops and recursion.

Stone establishes lifetime discipline. Bronze still checks dependencies.
Do not let Silver or Gold treat unmodelled storage as a proved value.
Silver (SLV-242) translates only the new- and delete-expressions Stone
accepted for the function: an object on the heap that the owner and its
loans point to, released with its destructor. The provers' pointer
checks apply to every access, so a mistake in the lifetime proof would
show as an invalid pointer rather than a proved value. A resettable
field and an array of objects keep the model limit.
See [executable traces](../examples/ownership/README.md).

## Local arrays

A local owner of `new T[n]{}` with arithmetic T may be indexed through the
original owner only: `p[i]` is read wherever a value is read, and
`p[i] = v;` or `p[i] op= v;` is a statement. With an array owner the
function may also assign its arithmetic locals. A write to an element is
rejected while a reference, a pointer into the array or a copy of the owner
is still used later. `q[i]` through a copy and `b[k]` through `&p[i]` are
rejected.

Between the allocation and the release counted loops may run:
`for (T i = a; i < b; ++i)` (or `<=`), or `for (T i = a; i > b; --i)` (or
`>=`), with an integer counter declared in it that the body does not
write. The body holds element writes, assignments, scalar declarations and
if/else; nothing in it releases, returns, breaks, continues, throws or
loops again. A function in the loop extension (owner inside an outer loop)
cannot have this loop.

Silver gives the array zeroed storage, of the constant length or of the
model's capacity, and a length. The length is checked first: below zero
or above PTRDIFF_MAX / sizeof(T) is the error `array new length out of
range`. A length that is not a constant is bounded as an input
(`local array size <= 16` by default). Each index is checked against the
length: `array index out of bounds`. The examples are in
[counted.cpp](../examples/ownership/counted.cpp).

## Analysis boundary

The translation unit's LoanContext caches immutable OwnershipFacts for
each function. LocalOwner checks syntax and identifies the original owner
and its allocation and release expressions. It never grants permission to
other functions. LoanChecker gives the scalar the place owner[*] and binds
pointer copies and references through its ordinary origin and loan tables.
The owner declaration is a sufficient identity within a single
iteration when every loan is confined to the body. A missing origin blocks acceptance.

The control-flow state carries a possible live obligation and a release
witness. At a join both can be present. Check the return before leaving its
block and check fallthrough at the exit. A released path rules out another
delete or a later use of a loan. Keep both arms even for constant conditions.

## Composed array storage

The owner buffer case combines a move-only array resource with an outer
copyable buffer. Assignment constructs the replacement before changing
the target. A loan into the old array must end before replacement.
The checks follow the fields and calls independently of class names.
Stone establishes lifetime and ownership. Silver uses a bounded array
and needs an index contract. Arbitrary allocator policies, uninitialized
storage and unrestricted pointer arithmetic remain outside this model.

### Bounded array moves in Silver

The array model pairs a private pointer to value-initialized arithmetic
elements with one private size field. For a move constructor, the two
initializers must exchange the source pointer with literal `nullptr`
and its length with literal zero. Move assignment must guard against
self-assignment, release the old array, perform both exchanges and
return the destination. The guard compares the actual object addresses.
The destination inherits the elements and both lengths. The source loses
its presence flag and both its modeled size and its size field become zero.

The bound reported by Silver applies to the proof. A constructor with an
unconstrained allocation size can still reach the growth limit. With two
elements and a precondition `i < n_`, index 1 is provable and index 2
violates the precondition, including after assignment to a former
four-element destination. See the direct and moved cases in
`tests/data/owner_review/{ctor,assign}.cpp`. This rule does not cover
arbitrary move assignment bodies or establish the behavior of an outer
copyable buffer.

## Exclusive chains

The local_owners test runs Pork on chains.cpp and checks accepted and
rejected clients. The independent local_owner_chain_model test exercises
the abstract transitions in Python.

Write E for an empty root and N for an owned head and a disjoint
chain. A complete chain is the least fixed point of E or N. The least
fixed point excludes cycles. Each allocated node is in exactly one
region. At an operation boundary each region has exactly one incoming
owning edge, including the root. A borrow never counts as that edge.

| Operation | Input | Output |
|---|---|---|
| construct | no root | E |
| prepend | E or N | N with the old region as its tail |
| failed allocation | E or N | unchanged |
| remove first | E | E |
| remove first | N | old head retired, tail becomes root |
| clear | E or N | E |

Opening N exposes a distinct head and a possibly empty tail. Save the
tail before retiring the head. No observation, escaping borrow, early
exit or throwing operation is allowed while an edge is being transferred.
Closing requires a fresh head or a detached node outside the tail.

Join by union of the two states. A loop header admits E and N. The
nonempty edge opens exactly one node and the back edge must reestablish
the invariant without a detached live node or loan. Removing one node
strictly decreases the finite chain length. Only E reaches the exit.
A local empty chain and an arbitrary nonempty chain therefore use the
same finite summary regardless of the number of allocations.

Reject self links, linking a tail to an ancestor, assigning an already
owned suffix to a second root, an escaping node pointer, recursive
node cleanup, and a loan spanning removal. For example, a.next = a
cannot close N and two roots with next = b cannot both own b.

## Graph boundary

A possible extension is a rooted ownership forest with explicit borrowed
edges between nodes. Ownership is a strict forest, even where loans are
cyclic. For each live node maintain its unique incoming owner and the
incoming loans that may still be read. At removal, compute the owned
subtree, then require every incoming loan from a survivor to be retired
or redirected before any destructor can observe the old target.

* Valid example. The root owns A and B. A borrows B, B borrows A.
  Retire both loans, then release the two children independently.
* Invalid ownership. A owns B and B owns A. No root can reach this cycle
  with exactly one incoming owner at each node.
* Invalid removal. The root owns A and B, and A borrows B. Deleting B
  while retaining a readable edge in A leaves a dangling loan.

With explicit nodes, owner traversal plus an incoming-edge index costs
O(V + E) time and space for a snapshot. For a merged abstract region,
one possible incoming loan can prevent deletion of any represented node.
Tracking distinct alternatives across branches can cost exponentially
many states. A safe join may lose the distinction and reject the update.

The implementation admits only the local predecessor repair protocol.
General cross edges, unbounded alias sets, shared ownership, external
iterators, callbacks during rewiring and deletion through borrowed edges
stay outside the grammar. The model tests exercise a decision criterion
for concrete snapshots. They do not enable new verdicts.

### Client boundary for exclusive chains

A parameterless void function such as
`void one() { Chain a; a.push_front(1); a.pop_front(); }` is accepted.
The first statement constructs the only root. Each subsequent statement
calls a checked method on that root with integer literals, if any.
The examples in chains.cpp isolate a parameter, a named constant,
two roots and an integer return. Each falls outside the current proof.

Possible extensions require separate checks.

- For scalar arguments, prove initialization and safe evaluation before
  mutation, including any calls or exceptional exits.
- For multiple roots, track disjoint ownership and the destruction order
  at every exit. Reject transfers until both roots can be updated together.
- For returns, check the expression before cleanup, prove that no loan
  escapes and verify cleanup on every returning path.

## A unique owner written by hand

[tests/unique_owner/unique_owner.cpp](../tests/unique_owner/unique_owner.cpp)
is a complete user-written unique owner of one int. It covers construction,
destruction, move construction, move assignment, the empty state, flow
requirements and pre- and postconditions. The class is an owning pointer
field (STN-106), not the local-owner grammar above. Each function carries
the level it shall reach, and the unique_owner test checks all of them
with `--gold`. Clients reach Gold. The destructor, the move constructor,
has_value and value reach Silver.

The form follows from the rules:

* A const reader copies `*p_` into a local and returns that local. Written
  as `p_ ? *p_ : fallback` the result is an lvalue of what `p_` owns, and
  STN-106 rejects it.
* A postcondition names the state through member functions (`has_value()`,
  `value()`), not the field. A lambda that uses the field is outside STN-106.
* A postcondition that Gold shall use calls only helpers without a
  postcondition of their own (has_value and value, not value_or): Gold does
  not build a witness through a helper's contract.
* PORK_OLD is not allowed in a constructor. A move constructor therefore
  has no postcondition, and its callers' proofs use its body.
* Self-assignment through a reference is rejected in the caller by Stone's
  aliasing rule. The guard in the move assignment operator is checked by
  that operator's own postcondition.
