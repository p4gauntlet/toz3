// Only one of the first two calls executes. Factoring it out of the conditional
// must preserve both results and the sequence of effects.
extern bit<8> sample();

control C(in bool choose, out bit<8> first, out bit<8> second) {
    apply {
        if (choose) {
            first = sample();
        } else {
            first = sample();
        }
        second = sample();
    }
}

control Stage(in bool choose, out bit<8> first, out bit<8> second);
package Top(Stage c);
Top(C()) main;
