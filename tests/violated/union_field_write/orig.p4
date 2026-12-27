#include <core.p4>
header H { bit<8> x; }
header_union U { H a; H b; }
struct S { U u; }
control C(inout S s) {
    // If s.u.a is valid, writing s.u.b.x preserves the validity of both headers.
    // In 0.p4, the write makes u_b valid and invalidates u_a.
    apply { s.u.b.x = 2; }
}
control Proto(inout S s);
package Top(Proto c);
Top(C()) main;
