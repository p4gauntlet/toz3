#include <core.p4>
header H { bit<8> x; }
header_union U { H a; H b; }
struct S { U u; }
control C(in S src, out S dst) {
    // If src.u.a is valid, copying the union makes dst.u.a valid.
    // In 0.p4, assigning the invalid src.u.b last clears the destination union.
    apply { dst.u = src.u; }
}
control Proto(in S src, out S dst);
package Top(Proto c);
Top(C()) main;
