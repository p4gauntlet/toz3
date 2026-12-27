// Stopping both parsers after eight rounds hides the extra byte consumed here.
#include <core.p4>

parser P(packet_in packet, out bit<8> count) {
    state start {
        count = 0;
        transition again;
    }
    state again {
        packet.advance(8);
        count = count + 1;
        transition select(count) {
            13: accept;
            default: again;
        }
    }
}

parser Proto(packet_in packet, out bit<8> count);
package Top(Proto p);
Top(P()) main;
