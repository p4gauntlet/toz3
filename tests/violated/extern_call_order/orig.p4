extern void startWork();
extern void finishWork();

control C(out bit<8> x) {
    apply {
        startWork();
        finishWork();
        x = 1;
    }
}
control Stage(out bit<8> x);
package Top(Stage c);
Top(C()) main;
