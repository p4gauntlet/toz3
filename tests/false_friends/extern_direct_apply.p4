extern Source {
    Source();
    @pure bit<8> read();
}

control Read(out bit<8> result) {
    Source() source;
    apply { result = source.read(); }
}

control Outer(out bit<8> result) {
    apply { Read.apply(result); }
}

control C(out bool different) {
    Outer() a;
    Outer() b;
    apply {
        bit<8> x;
        bit<8> y;
        // The implicit Read instances belong to different enclosing controls.
        a.apply(x);
        b.apply(y);
        different = x != y;
    }
}

control Stage(out bool different);
package Top(Stage c);
Top(C()) main;
