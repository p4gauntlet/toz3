// Entries 1: set_value(10) and 2: set_value(20) disprove this simplification.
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
        t.apply();
        k = 2;
        t.apply();
        different = false;
    }
}

control Stage(out bool different);
package Top(Stage c);
Top(C()) main;
