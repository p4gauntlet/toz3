#include <core.p4>

header H { bit<8> data; }
struct Headers { H first; H second; }

control Deparser(packet_out packet, in Headers h) {
    apply {
        packet.emit(h);
    }
}

control Stage(packet_out packet, in Headers h);
package Top(Stage d);
Top(Deparser()) main;
