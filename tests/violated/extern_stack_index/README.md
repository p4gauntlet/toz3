# Removing an extern call for an out-of-range stack index

In [orig.p4](orig.p4), we call `record(stack[index].data)` on a stack of
two headers. In [0.p4](0.p4), we show how `HSIndexSimplifier` transforms
this call into two conditional calls, one for each element of the stack.

Consider an input for which `index` is 2. The [P4 specification](https://github.com/p4lang/p4-spec/blob/0370191bea5d26cd17c3ed25a6849d2df306b56b/p4-16/spec/P4-16-spec.adoc#sec-uninitialized-values-and-writing-invalid-headers)
leaves the value of `stack[2].data` unspecified. The original program
still calls `record` once. In the transformed program, neither condition
holds, so the control never calls `record`. For example, if `record`
increments a counter on every call, the two programs differ by one
increment irrespective of the value of `data`.

We can detect this difference with `p4compare --allow-undefined` because
we compare the sequence of calls independently of their arguments. The
P4C programs `array_field.p4` and `control-hs-index-test5.p4` exhibit the
same behavior.
