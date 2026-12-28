#include <core.p4>

control C(out bool different) {
    bit<8> k;
    bit<8> value;
    action set_value(bit<8> v) { value = v; }
    table t {
        key = { k: exact; }
        actions = { set_value; @defaultonly NoAction; }
        const default_action = NoAction();
        size = 2;
    }
    apply {
        value = 0;
        k = 1;
        bool first = t.apply().hit;
        bit<8> saved = value;
        k = 2;
        bool second = t.apply().hit;
        different = first && second && saved != value;
    }
}

control Stage(out bool different);
package Top(Stage c);
Top(C()) main;
