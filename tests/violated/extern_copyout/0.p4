extern Cell {
    Cell();
    @noSideEffects void read(inout bit<8> key);
}

control C(in bit<1> i, in bit<8> x, out bit<8> result) {
    Cell() cells[2];
    apply {
        result = x;
        cells[1 - i].read(result);
    }
}
control Stage(in bit<1> i, in bit<8> x, out bit<8> result);
package Top(Stage c);
Top(C()) main;
