// The two entries (x, 1) and (x, 2) can select a and b, respectively.
#include <core.p4>

control C(in bit<8> x, out bool observed) {
    apply {
        observed = false;
    }
}

control Stage(in bit<8> x, out bool observed);
package Top(Stage c);
Top(C()) main;
