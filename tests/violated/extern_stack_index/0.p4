header H { bit<8> data; }
extern void record(in bit<8> data);

control C(in H[2] stack, in bit<8> index) {
    apply {
        if (index == 0) {
            record(stack[0].data);
        } else if (index == 1) {
            record(stack[1].data);
        }
    }
}

control Stage(in H[2] stack, in bit<8> index);
package Top(Stage c);
Top(C()) main;
