extern Sink {
    Sink();
    void put(in bit<8> data);
}

control C(in bit<8> x) {
    Sink() a;
    Sink() b;
    apply {
        b.put(x);
        a.put(x + 1);
    }
}
control Stage(in bit<8> x);
package Top(Stage c);
Top(C()) main;
