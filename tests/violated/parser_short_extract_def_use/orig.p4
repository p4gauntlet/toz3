#include <core.p4>
header H { bit<8> x; }
struct Headers { H first; H second; }
parser P(packet_in packet, out Headers headers) {
    state start {
        packet.extract(headers.first);
        // On the one-byte packet 0x04, the second extract rejects before x is set to 2.
        // Removing this assignment in 0.p4 leaves the first header valid with x = 4.
        headers.first.x = 1;
        packet.extract(headers.second);
        headers.first.x = 2;
        transition accept;
    }
}
parser Proto(packet_in packet, out Headers headers);
package Top(Proto p);
Top(P()) main;
