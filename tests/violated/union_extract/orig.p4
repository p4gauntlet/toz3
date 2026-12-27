#include <core.p4>
header H { bit<8> x; }
header_union U { H a; H b; }
struct S { U u; }
parser P(packet_in packet, inout S s) {
    // With s.u.b valid and one byte available, extracting s.u.a invalidates s.u.b.
    // In 0.p4, both headers are valid after extraction.
    state start { packet.extract(s.u.a); transition accept; }
}
parser Proto(packet_in packet, inout S s);
package Top(Proto p);
Top(P()) main;
