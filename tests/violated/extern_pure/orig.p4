struct Data { bit<8> key; bit<8> value; }
@pure extern bit<8> lookup(in Data data);

control C(in bit<8> x, out bit<8> result) {
    apply {
        Data data = { x, 0 };
        result = lookup(data);
    }
}
control Stage(in bit<8> x, out bit<8> result);
package Top(Stage c);
Top(C()) main;
