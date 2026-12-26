header H { bit<8> data; }
extern void record(in bit<8> data);

control C(in H[2] stack, in bit<8> index) {
    apply {
        // An out-of-range read produces an unspecified value. The call still runs.
        record(stack[index].data);
    }
}

control Stage(in H[2] stack, in bit<8> index);
package Top(Stage c);
Top(C()) main;
