#include <core.p4>

header H { bit<8> data; }
struct Headers { H first; H second; }

control Deparser(packet_out packet, in Headers h) {
    apply {
        // The output differs when both headers are valid and carry different data.
        packet.emit(h.second);
        packet.emit(h.first);
    }
}

control Stage(packet_out packet, in Headers h);
package Top(Stage d);
Top(Deparser()) main;
