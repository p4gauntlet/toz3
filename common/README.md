# Interpreter architecture

To check whether a compiler pass preserves a P4 program's behavior, we interpret the program before and after the pass and compare their outputs. We represent inputs symbolically so that the comparison covers many executions at once. The solver looks for an input on which the two programs disagree.

Our interpreter constructs a **functional representation** of each programmable block: a tuple of expressions that gives the block's outputs in terms of its inputs and modeled environment. This follows the terminology of the [Gauntlet paper, §5.2 and Figure 3](https://www.usenix.org/system/files/osdi20-ruffy.pdf#page=8). We construct this representation by **symbolic execution with state merging**. Branches become if-then-else (`ite`) expressions, and assignments update the expressions associated with program variables.

## Representing programs in functional form

The interpreter maintains a symbolic store that maps program locations to expressions. For example, consider the following fragment:

```p4
if (choose) {
    x = x + 1;
} else {
    x = 0;
}
y = x + 2;
```

We interpret both branches from the same incoming state and select between their results using the branch condition:

```text
x_out = ite(choose_in, x_in + 1, 0)
y_out = ite(choose_in, x_in + 1, 0) + 2
```

Arithmetic follows the P4 type. For a fixed-width value, addition is bit-vector addition and includes overflow. After the branches merge, we interpret the assignment to `y` once using the merged value of `x`. We do not need to repeat the common continuation for every preceding execution path.

This technique moves control-flow choices into the expressions that describe program data. The expressions form a directed acyclic graph (DAG), so repeated subexpressions can share the same representation. State merging reduces repeated interpretation, but it does not eliminate the cost of representing many distinct effects.

The paper describes the result as a single nested if-then-else expression whose branches return output tuples. The current interpreter also merges individual fields. These two forms express the same selection:

```text
ite(c, (a, b), (d, e)) = (ite(c, a, d), ite(c, b, e))
```

Thus, **ite-based symbolic summary** describes the result, while **symbolic execution with state merging** describes how we construct it. We use *functional representation* for the overall model.

## Comparing observable outputs

Each programmable block of the architecture instantiated by `main` has an independent summary. We compare corresponding blocks rather than simulating an entire target pipeline. This is also the boundary used in the paper: for example, the parser and ingress control have separate input–output semantics.

This choice lets us check transformations without modeling a target's scheduling or runtime. It also means that a block is checked over its admissible symbolic inputs, not just the states reachable from a particular preceding pipeline stage. A difference remains visible even if a later block would discard it.

The summaries expose parameter values and header validity. For the parser, we also record acceptance, the parser error, and the packet cursor. We record termination separately and mask output values on nonterminating paths. These observations determine which changes the validator can detect.

Let `F_P(I, E)` denote the output tuple for program `P`, where `I` contains its inputs and `E` describes the modeled environment. Let `A(I, E)` constrain the admissible inputs. The basic comparison asks whether the following formula is satisfiable:

```text
A(I, E) ∧ F_before(I, E) ≠ F_after(I, E)
```

A satisfying assignment identifies a disagreement under the model. An unsatisfiable query establishes equality for the modeled observations and assumptions. It does not establish correctness of the interpreter or of environment behavior that we have abstracted away.

The output tuple is an SMT **term**: it denotes a value. The inequality above is an SMT **formula**: it denotes a proposition. The paper often calls both “Z3 formulas.” This is understandable shorthand, but distinguishing the two makes the representation clearer. Our queries are quantifier-free; symbolic inputs are free constants whose values the solver chooses. Quantifier-free does not mean that every query is inexpensive.

One can also write an input–output relation `A(I, E) ∧ O = F_P(I, E)`. Calling this a *symbolic transition relation* is reasonable if one block invocation is a transition. However, the interpreter directly constructs output terms, so *functional representation* is more specific and closer to the paper's description.

## Preserving structure and validity

We retain P4's data structures during interpretation. Scalar values contain SMT terms. Structs, headers, unions, and stacks organize these values and implement the operations defined for their types. We decompose aggregates into scalar observations when constructing their output summaries.

A header has both field values and a validity bit. We represent these separately because modifying data does not necessarily change validity. A header union also constrains its members: at most one member may be valid. Consequently, an operation on one member can affect the entire union.

For example, making a union member valid invalidates its siblings. Under the specification's [union-operation rules](https://github.com/p4lang/p4-spec/blob/main/p4-16/spec/P4-16-spec.adoc#sec-expr-hu), invalidating a member clears the union. Copying a whole union transfers its state, while assigning to an individual member applies that member's validity effects. Writing a field of an invalid union member can make data unspecified without changing validity. Treating a union as a collection of unrelated headers would miss these distinctions.

We distinguish executing an operation from merging its results. A merge selects existing field and validity values; it does not invoke validity methods again. Otherwise, merging two states could introduce an effect that neither branch performed. A write through a symbolic stack index similarly guards all affected values, including the siblings of a selected union member.

Input constraints must survive compiler transformations. For instance, flattening a union into separate headers does not make previously illegal input combinations admissible. We retain the source's input constraints during comparison and identify header-input validity by position within a parameter rather than by compiler-generated member names.

## Preserving evaluation order

P4 expressions may change state as well as produce values. We therefore save both argument values and copy-out destinations in source order. We then execute the callee with local bindings and copy its results to the saved destinations.

Saving a destination matters when its receiver or index has side effects. Re-evaluating it after the call could select a different location or repeat an effect. We evaluate it once even if a symbolic index represents several possible locations. Calls through extern arrays follow the same rule.

Return, exit, break, continue, and parser rejection also affect which statements execute. We retain the conditions under which these events occur and preserve their states separately from paths that continue. A traversal flag stops interpretation when the entire current branch has completed; symbolic guards handle completion on only some inputs.

In particular, rejection preserves the state at the failure point. A failed extraction does not assign its output, but earlier successful extractions and assignments remain observable. Recording only an error flag on the final normal state would lose these effects.

## Handling undefined values

An unknown input is a legitimate value that the solver may choose. An undefined value instead identifies data for which the source program does not prescribe a result. Reading an invalid header's field is one example. We represent undefined data symbolically and mask exported fields according to their header's validity.

When undefined-behavior filtering is enabled, the comparator computes a condition under which each source output is defined. This condition depends on the branch selected by an `ite`:

```text
defined(ite(c, a, b)) = defined(c) ∧ ite(c, defined(a), defined(b))
```

An undefined read in one branch therefore does not invalidate an observation made through the other branch. For output `j`, we look for a disagreement satisfying:

```text
admissible_inputs ∧ defined(source_j) ∧ source_j ≠ target_j
```

This check is source-directed: the target must preserve an observation where the source defines it. We do not discard all outputs merely because one field is undefined. This differs from the taint-substitution procedure described in [§5.2 of the paper](https://www.usenix.org/system/files/osdi20-ruffy.pdf#page=9). The current implementation computes guarded definedness instead of replacing tainted expressions with concrete values. It remains a check over the selected observations, rather than a general relational model of unspecified behavior.

## Modeling packets, tables, and externs

**Packets.** We represent packet contents using uninterpreted read functions indexed by packet identity, position, and width. Equal-width lookahead and extraction at the same position therefore observe the same data. We model length checks, cursor movement, extraction validity, and rejection explicitly. This avoids materializing a packet byte array, but reads of different widths are not generally constrained to be views of the same bytes. Runtime `varbit` lengths are also only partially modeled.

**Interpreting tables.** Consider a [control](../tests/violated/table_arguments/orig.p4) that applies the same table twice, first with key 1 and then with key 2. Suppose the control plane installs two entries, `1: set_value(10)` and `2: set_value(20)`. Both lookups hit and execute the same action, but the first sets `value` to 10 and the second sets it to 20. If we use a single symbolic entry for both lookups, we miss this execution.

In [Figure 3 of the Gauntlet paper](https://www.usenix.org/system/files/osdi20-ruffy.pdf#page=8), we used a symbolic match and a symbolic action to avoid enumerating the entries in a table. We extend this approach to repeated lookups by representing the choice of action and each argument supplied by the control plane as uninterpreted functions of the entire key. For the example above, Z3 can assign `arg(1) = 10` and `arg(2) = 20`. If we look up key 1 again, we obtain the same action and argument. We still execute the action each time, since it may read or modify other variables.

We use the same functions for corresponding table instances before and after a compiler pass. [Two instances of the same control](../tests/false_friends/table_lookup.p4) can have different table contents. Following the [P4₁₆ execution rules](https://p4.org/wp-content/uploads/sites/53/p4-spec/docs/P4-16-v1.2.4.html#sec-mau-semantics), we evaluate each key expression once, in order. The same conditions determine which action we execute, the values of `hit` and `miss`, and [which branch of a switch on `action_run` we take](../tests/violated/table_actions/orig.p4). On a miss, `action_run` identifies the [default action](../tests/violated/table_default/orig.p4).

We assume a fixed control-plane configuration during the execution of a block. We use the default action in the program even when the control plane can change it. We match explicit entries in declaration order. For `const entries`, these entries determine the entire lookup. For mutable entries, we also consider configurations in which the control plane has replaced the initial entries.

We do not model table capacity, target-specific priorities, or action selectors. For example, a [PSA action selector](https://p4.org/wp-content/uploads/sites/53/p4-spec/docs/PSA-v1.2.html#sec-action-selector) uses `selector` fields to choose a group member after a match. Since we include these fields in the lookup key, changing only a `selector` field can turn a hit into a miss in our model. A counterexample may therefore describe an execution that is impossible on the target. [P4Testgen](https://doi.org/10.1145/3603269.3604834) models the target's pipeline and generates concrete packets and control-plane configurations for end-to-end tests.

**Interpreting extern calls.** How do we determine whether a compiler pass preserves the behavior of a program if we do not know how the target implements its externs? Consider the following [P4 fragment](../tests/violated/extern_repeated_call/orig.p4):

```p4
bit<8> first = sample();
bit<8> second = sample();
x = first - second;
```

Suppose a compiler pass [replaces the subtraction with zero](../tests/violated/extern_repeated_call/0.p4) and retains both calls. If we use the same symbolic variable for both return values, we conclude that the transformation is correct. However, `sample` could return the value of a counter and then increment it. In this case, the two calls return different values.

In [§5.2 of the Gauntlet paper](https://www.usenix.org/system/files/osdi20-ruffy.pdf#page=9), we used a fresh Z3 variable for each return value. In ToZ3, we also want corresponding calls in the original and transformed programs to agree whenever they operate on the same state and inputs. We therefore model `sample` using two uninterpreted functions, one for the change in state and one for the return value. For the example above, we obtain the following functional representation:

```text
h1 = step_sample(0)
h2 = step_sample(h1)
x  = result_sample(h1) - result_sample(h2)
```

Z3 can now assign different values to `result_sample(h1)` and `result_sample(h2)` and thus find a counterexample to the transformation.

More generally, we maintain a variable, `$extern_history`, that summarizes the effects of extern calls in a programmable block. We initialize it to zero. For a call `r.f(a)` that may have side effects, we update its value from `h` to `step_f(r, h, a)`, where `r` identifies the extern instance and `a` denotes the input values. We use a separate function of the updated state for the return value and for each `out` and `inout` parameter. A method marked `@noSideEffects` can read the state but leaves it unchanged. The result of a `@pure` method depends only on the instance and its inputs.

We evaluate arguments once, from left to right, and supply their values in parameter order. We include the initial value of each `inout` parameter. For a header, we include its validity bit and mask its fields if the header is invalid.

To distinguish extern instances, we use their paths. For example, in [this program](../tests/false_friends/extern_alias.p4), we instantiate the same control twice. Both instances call `shared.put` on the same object, `s`, but each calls `local.put` on a different object, `a.local` or `b.local`. For an array of externs, the index determines which instance we use.

**Detecting a missing call.** Consider the call `record(stack[index].data)` on a [stack of two headers](../tests/violated/extern_stack_index/orig.p4). If `index` is 2, the value of `data` is unspecified. However, `record` may increment a counter irrespective of its argument. Since `$extern_history` depends on the argument, comparing this variable alone may cause us to miss [the removal of the call](../tests/violated/extern_stack_index/0.p4) with `--allow-undefined`.

We therefore maintain a second variable, `$extern_calls`. For each extern call that may have side effects, we record the method and the instance on which we call it. This allows us to compare the sequence of calls independently of their arguments. We merge both variables at branches and include their final values in the output of the block.

**Emitting headers.** P4 specifies the behavior of `packet_out.emit`. For example, suppose we call `packet.emit(h)` on a [struct with two headers](../tests/violated/emit_order/orig.p4), `first` and `second`. A compiler pass can replace this call with `packet.emit(h.first)` followed by `packet.emit(h.second)`. To validate this transformation, we evaluate the argument [once](../tests/false_friends/emit_aggregate.p4) and record the bits of each valid, nonempty header in `$extern_history` in declaration order. If a pass [reverses the order](../tests/violated/emit_order/0.p4), we can detect the error by choosing two valid headers with different data.

**Limitations.** We use a 32-bit value for each history. Distinct sequences of calls may produce the same value. We also assume that the compiler preserves instance paths, omit constructor settings, and may conflate overloads with the same name and argument types after flattening. Conversely, we may report a false alarm if a target allows two calls to execute in either order or if a pass changes both the format string and the arguments of `log_msg` while preserving the printed message. For `emit`, we retain header boundaries and use the maximum width of `varbit` fields. Hence, two sequences of calls that produce the same packet may have different representations.

## Obtaining finite summaries for cycles

The paper motivates translation validation using P4's finite-state, finite-time character. In the interpreter, we must still construct a finite expression for every supported execution. The current implementation makes this obligation explicit for loops and the parser.

For ordinary loops, we use exact arithmetic summaries for supported additive patterns. Otherwise, we interpret iterations up to an implementation limit and report an unsupported feature if the limit is exceeded. We recognize nontermination only when restricted conditions make a repeated state sufficient evidence; seeing the same counter value alone is not enough.

**Bounding parser cycles.** Consider a parser that extracts a header into the next element of a header stack on each traversal of a cycle. If the stack has four elements, at most four extractions can succeed. An attempt to extract a fifth header causes the parser to reject the packet. More generally, we can bound the number of successful traversals by the remaining capacity of the stacks if every cycle consumes at least one slot and no operation can restore a slot. An extraction on one path through the parser does not suffice if another path can traverse the cycle without performing the extraction.

**Handling parsers without a stack bound.** Consider [two parsers](../tests/violated/parser_counter) that advance the packet cursor by one byte and increment a counter on each iteration. The [first parser](../tests/violated/parser_counter/orig.p4) accepts when the counter reaches 12 and the [second](../tests/violated/parser_counter/0.p4) when it reaches 13. A 12-byte packet suffices to distinguish the two programs. The first parser accepts the packet, whereas the second rejects it with `PacketTooShort`. If we stop interpreting both parsers after eight iterations, we miss this difference.

To decide when to continue interpreting a parser, we use the values that we already store in the parser's worklist. In each round, we merge paths that reach a common state and defer transitions along back edges to the next round. In our example, the only state on the worklist at the start of each subsequent round is `again`. After seven and eight iterations, the values of `count` are 7 and 8. Thus, for the first parser, the distance to the `accept` case in `select(count)` decreases from 5 to 4.

After eight rounds, we allow one additional round if the following conditions hold:

1. The same state is the only state on the worklist at the start of two consecutive rounds.
2. The state selects on a single bit-vector variable with a concrete value. Its distance to the nearest constant case leading to `accept` or `reject` has decreased.
3. This distance does not exceed the number of rounds remaining before we reach the limit of 64 rounds.

We repeat this check after each additional round. Since we compare distances, we can also handle a [parser that counts down by two](../tests/violated/parser_counter/1.p4).

Progress in one round does not guarantee that the parser will terminate. We therefore interpret each transition, including the check that the packet contains enough bytes. When we reach the execution limit, we issue a warning and reject the remaining paths with `ParserTimeout`, preserving the state of each path at that point. The limits of eight and 64 rounds apply only when we cannot derive a bound from the header stacks.

## Interpreting programs before and after lowering

Like the interpreter described in the paper, we interpret P4C's IR without first running the compiler's normal lowering passes. Those passes may contain the defect we want to detect. Applying them before interpretation could remove the difference between the source and transformed programs.

This requires us to resolve declarations and types during interpretation. Generic calls use call-local inference: match parameter and argument types, solve for the declaration's type variables, and specialize the callee. We follow the local approach described by Doenges et al. in *Petr4*. Type inference is separate from effectful evaluation, so determining an argument's type does not execute it again. Constructors and architecture instantiation use the same principle.

The goal is a common semantic model for several IR levels. High-level operations and their lowered forms should agree on their symbolic outputs, even when their statements and data structures differ.

## Implementation map

| Responsibility | Main implementation |
| --- | --- |
| Architecture instantiation and output summaries | [create_z3.cpp](create_z3.cpp) |
| Symbolic store, calls, and statement effects | [state.cpp](state.cpp), [visitor_interpret.cpp](visitor_interpret.cpp), [expressions.cpp](expressions.cpp) |
| Scalar and structured values | [type_simple.cpp](type_simple.cpp), [type_complex.cpp](type_complex.cpp), [operands.cpp](operands.cpp) |
| Parser execution, packets, and loops | [parser.cpp](parser.cpp), [packet.cpp](packet.cpp), [loops.cpp](loops.cpp) |
| Tables | [type_table.cpp](type_table.cpp) |
| Type inference and specialization | [type_inference.cpp](type_inference.cpp), [visitor_specialize.cpp](visitor_specialize.cpp) |
| Comparison and definedness | [compare.cpp](../compare/compare.cpp) |

See the [test guide](../tests/README.md) for execution limits, test commands, and regression expectations.
