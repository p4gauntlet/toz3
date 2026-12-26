// https://github.com/nyu-systems/gauntlet/issues/46
action g(inout bit<8> b) { b = ~b; }
action f(inout bit<8> b) { g(b); }

control C(out bit<8> x, out bit<8> y, out bit<8> z) {
    action g(inout bit<8> b) { b = 0x99; }
    action local(inout bit<8> b) { g(b); }

    apply {
        x = 0x0f;
        f(x);       // The global f calls the global g, so x becomes 0xf0.
        y = 0;
        local(y);   // The local action calls the local g, so y becomes 0x99.
        z = y;
        .g(z);      // The explicit global call sets z to 0x66.
    }
}

control Stage(out bit<8> x, out bit<8> y, out bit<8> z);
package Top(Stage c);
Top(C()) main;
