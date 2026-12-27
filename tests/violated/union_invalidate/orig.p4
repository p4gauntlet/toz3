#include <core.p4>
header H { bit<8> x; }
header_union U { H a; H b; }
struct S { U u; }
control C(inout S s) {
    // If s.u.a is valid, calling setInvalid() on b clears the union.
    // In 0.p4, invalidating the separate header u_b leaves u_a valid.
    apply { s.u.b.setInvalid(); }
}
control Proto(inout S s);
package Top(Proto c);
Top(C()) main;
