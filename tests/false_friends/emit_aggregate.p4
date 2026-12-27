#include <core.p4>

header H { bit<8> data; }
struct Headers { H first; H[2] rest; }

Headers next(in Headers h, inout bit<8> n) {
    n = n + 1;
    return h;
}

control Deparser(packet_out packet, in Headers h, out bit<8> count) {
    apply {
        // Expanding emit must preserve header order and evaluate next exactly once.
        count = 0;
        packet.emit(next(h, count));
    }
}

control Stage(packet_out packet, in Headers h, out bit<8> count);
package Top(Stage d);
Top(Deparser()) main;
