/*
 * ztwire — carrying codec for IEEE-754 specials across JSON-ish landscapes.
 * Public library surface (SPEC_v1 §8: pure stream functions, no registries).
 *
 * Layers: zt-core classifies (ztrth.h), zt-frame moves bits (ztframe.h),
 * ztwire maps specials <-> inert "@zt:" markers on a JSON text stream.
 *
 * All three entry points are single-pass FILE*-to-FILE* stream transforms.
 * They never rewrite anything except markers (and the "@@zt:" user-string
 * escape); spellings of numbers are sacred. Errors go to stderr; the return
 * value is the process exit-code contract: 0 clean, 1 syntax/usage,
 * 2 decode refusal, 3 inventory found dangerous specials.
 *
 * The CLI (tools/ztwire_cli.c) is a thin wrapper over this header. Ports
 * link libzt.a or vendor src/ztwire_lib.c directly.
 */
#ifndef ZTWIRE_H
#define ZTWIRE_H

#include <stdio.h>

#define ZTWIRE_SPEC_VERSION 1

typedef struct {
    int dialect_py;   /* encode input: also accept bare NaN/Infinity/Inf (py, julia, R) */
    int target_py;    /* decode output: carrier literals instead of inert markers */
    int downgrade;    /* decode: explicit loss of NaN payload -> system qNaN */
} ztwire_opts;

/* encode: specials -> "@zt:" markers. Returns 0, or 1 on syntax error. */
int ztwire_encode(FILE *in, FILE *out, const ztwire_opts *o);

/* decode: markers -> carrier values. Returns 0; 1 syntax; 2 refusal.
 * When dry is set, nothing is written to out (check mode). */
int ztwire_decode(FILE *in, FILE *out, const ztwire_opts *o, int dry);

/* inventory: count value classes on the stream. Returns 0, or 3 when
 * dangerous specials are present. json_out selects machine-readable form. */
int ztwire_inventory(FILE *in, FILE *out, int json_out);

#endif /* ZTWIRE_H */
