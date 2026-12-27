#include <core.p4>
header H { bit<8> x; }
header_union U { H a; H b; }
control C(inout U u) {
    // Writing u.a.x leaves u.a valid. In 0.p4, u is still a union, so the
    // added call to u.b.setInvalid() also invalidates u.a.
    apply { if (u.a.isValid()) { u.a.x = 2; } }
}
control Proto(inout U u);
package Top(Proto c);
Top(C()) main;
