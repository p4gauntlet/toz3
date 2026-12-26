// The exit depends on a countdown, while count records the bytes consumed.
#include <core.p4>

parser P(packet_in packet, out bit<8> count) {
    bit<8> remaining;
    state start {
        count = 0;
        remaining = 26;
        transition again;
    }
    state again {
        packet.advance(8);
        count = count + 1;
        remaining = remaining - 2;
        transition select(remaining) {
            0: accept;
            default: again;
        }
    }
}

parser Proto(packet_in packet, out bit<8> count);
package Top(Proto p);
Top(P()) main;
