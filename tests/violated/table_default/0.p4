// An empty table executes fallback, so the switch can set missed to true.
control C(in bit<8> k, out bool missed) {
    apply {
        missed = false;
    }
}

control Stage(in bit<8> k, out bool missed);
package Top(Stage c);
Top(C()) main;
