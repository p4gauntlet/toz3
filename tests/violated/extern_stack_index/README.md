# An out-of-range stack read still evaluates the call

`orig.p4` calls `record` once for every index. At index 2 the stack has no
such element. The P4 specification permits an unspecified value for the
[field read](https://github.com/p4lang/p4-spec/blob/0370191bea5d26cd17c3ed25a6849d2df306b56b/p4-16/spec/P4-16-spec.adoc#sec-uninitialized-values-and-writing-invalid-headers).
An implementation of `record` can increment a counter regardless of the
value it receives.

`0.p4` shows the branches that `HSIndexSimplifier` generates. Neither
branch runs for index 2. `p4compare --allow-undefined` detects the missing
call without relying on a particular value for the field. The P4C samples
`array_field.p4` and `control-hs-index-test5.p4` exhibit the same change.
