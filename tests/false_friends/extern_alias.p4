extern Sink {
    Sink();
    void put(in bit<8> key, in bit<8> value);
}

control Child(in bit<8> x)(Sink shared) {
    Sink() local;
    apply {
        shared.put(value = x, key = 0);
        local.put(1, x);
    }
}

control C(in bit<8> x) {
    Sink() s;
    Child(s) a;
    Child(s) b;
    apply {
        // Inlining must preserve the shared receiver and the two local instances.
        a.apply(x);
        b.apply(x + 1);
    }
}
control Stage(in bit<8> x);
package Top(Stage c);
Top(C()) main;
