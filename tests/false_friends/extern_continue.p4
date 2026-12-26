extern bool again();
extern void finished();

control C() {
    action run() {
        for (bit<8> i in 1..2) {
            if (again()) { continue; }
            return;
        }
        // This call is reachable if both calls to again() returned true.
        finished();
    }
    apply { run(); }
}

control Stage();
package Top(Stage c);
Top(C()) main;
