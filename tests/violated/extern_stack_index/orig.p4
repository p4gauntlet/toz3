header H { bit<8> data; }
extern void record(in bit<8> data);

control C(in H[2] stack, in bit<8> index) {
    apply {
        // When index is 2, the argument is unspecified, but record still runs.
        // HSIndexSimplifier skips the call in 0.p4. If record increments a
        // counter on every call, the two programs differ by one increment.
        record(stack[index].data);
    }
}

control Stage(in H[2] stack, in bit<8> index);
package Top(Stage c);
Top(C()) main;
