#include <core.p4>

control C(in bit<8> k, out bool missed) {
    action fallback() {}
    table t {
        key = { k: exact; }
        actions = { NoAction; @defaultonly fallback; }
        const default_action = fallback();
    }
    apply {
        missed = false;
        switch (t.apply().action_run) {
            fallback: { missed = true; }
        }
    }
}

control Stage(in bit<8> k, out bool missed);
package Top(Stage c);
Top(C()) main;
