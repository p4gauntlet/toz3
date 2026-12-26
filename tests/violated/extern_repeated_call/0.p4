// Both calls still execute, but the result incorrectly assumes they agree.
extern bit<8> sample();

control C(out bit<8> x) {
    apply {
        sample();
        sample();
        x = 0;
    }
}

control Stage(out bit<8> x);
package Top(Stage c);
Top(C()) main;
