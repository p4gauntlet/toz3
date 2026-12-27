#include <core.p4>

control C(in bit<8> x, out bool observed) {
    bit<8> k;
    bit<8> value;
    action a() { value = 1; }
    action b() { value = 2; }
    table t {
        key = { x: exact; k: exact; }
        actions = { a; b; @defaultonly NoAction; }
        const default_action = NoAction();
    }
    apply {
        value = 0;
        k = 1;
        t.apply();
        bool first = value == 1;
        k = 2;
        observed = false;
        switch (t.apply().action_run) {
            b: { observed = first && value == 2; }
        }
    }
}

control Stage(in bit<8> x, out bool observed);
package Top(Stage c);
Top(C()) main;
