// https://github.com/nyu-systems/gauntlet/issues/19
extern bit<8> sample();

control C(out bit<8> x) {
    apply {
        bit<8> first = sample();
        bit<8> second = sample();
        x = first - second;
    }
}

control Stage(out bit<8> x);
package Top(Stage c);
Top(C()) main;
