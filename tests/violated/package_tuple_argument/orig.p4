package Top(tuple<bit<8>, tuple<bit<8>, bit<16>>> cfg);
const tuple<bit<8>, tuple<bit<8>, bit<16>>> config = { 8w1, { 8w2, 16w300 } };
Top(config) main;
