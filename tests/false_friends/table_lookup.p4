#include <core.p4>

control Lookup(in bit<8> k, out bit<8> result) {
    action set_value(bit<8> v) { result = v; }
    action fallback() { result = 0; }
    table t {
        key = { k: exact; }
        actions = { set_value; NoAction; @defaultonly fallback; }
        const default_action = fallback();
    }
    apply {
        result = 2;
        switch (t.apply().action_run) {
            fallback: { result = 1; }
        }
    }
}

control C(in bit<8> x, out bool same, out bool other) {
    Lookup() a;
    Lookup() b;
    apply {
        bit<8> first;
        bit<8> second;
        bit<8> third;
        a.apply(x, first);
        a.apply(x, second);
        b.apply(x, third);
        // Inlining must preserve both applications of a.t and distinguish b.t.
        same = first == second;
        other = first != third;
    }
}

control Stage(in bit<8> x, out bool same, out bool other);
package Top(Stage c);
Top(C()) main;
