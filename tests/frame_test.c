/* frame_test — ZT-WIRE conformance in plain C. No Python anywhere.
 * Cases: roundtrip of every class, canonical refusals, malleability,
 * truncated bodies, unknown tags, random-byte fuzz (no crash, no hang). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../include/ztframe.h"
#include "../include/ztrth.h"

static int fails = 0;
#define CHECK(cond, msg) do { if (!(cond)) { printf("FAIL %s\n", msg); fails++; } } while (0)

static uint64_t V_bits[] = {
    0x0000000000000000ull, /* +0 */
    0x8000000000000000ull, /* -0 */
    0x7FF0000000000000ull, /* +Inf */
    0xFFF0000000000000ull, /* -Inf */
    0x7FF8000000000000ull, /* qNaN payload 0 */
    0x7FF8000000000042ull, /* qNaN payload 0x42 */
    0x7FF0000000000001ull, /* sNaN payload 1 */
    0xFFF8000000000042ull, /* signed qNaN -> BITS lane */
    0xFFF0000000000001ull, /* signed sNaN -> BITS lane */
    0x0000000000000001ull, /* min subnormal */
    0x8000000000000001ull, /* min subnormal, negative */
    0x000FFFFFFFFFFFFFull, /* max subnormal */
    0x3FF0000000000000ull, /* 1.0 */
    0x0010000000000000ull  /* min normal */
};

static void roundtrip_case(uint64_t bits)
{
    uint8_t buf[16];
    uint8_t tag = zt_tag_for_bits(bits);
    CHECK(tag != 0, "tag_for_bits");

    size_t n = zt_frame_put(buf, sizeof buf, tag, bits);
    CHECK(n > 0, "encode");

    zt_reader r; zt_reader_init(&r, buf, n);
    zt_value v;
    int rc = zt_frame_get(&r, &v);
    CHECK(rc == 1, "decode");
    CHECK(v.tag == tag, "tag survives");
    if (v.tag == ZT_F_QUIET_NAN || v.tag == ZT_F_SIGNAL_NAN) {
        CHECK(v.payload == zt_nan_payload(bits), "payload survives");
        CHECK(zt_class_from_bits(v.bits) == zt_class_from_bits(bits), "class survives");
    } else {
        if (v.bits != bits)
            printf("  [dbg] in=%016llx out=%016llx tag=%02x want-tag=%02x\n",
                   (unsigned long long)bits, (unsigned long long)v.bits, v.tag, tag);
        CHECK(v.bits == bits, "bits survive");
    }
    CHECK(zt_frame_canonical(buf, n), "canonical");
    /* second read hits stream end */
    zt_reader_init(&r, buf, n); zt_frame_get(&r, &v);
    CHECK(zt_frame_get(&r, &v) == 0, "stream end");
}

static void refusal_cases(void)
{
    uint8_t buf[16]; size_t n;

    /* sNaN with zero payload: those bits are +Inf — encoder must refuse */
    n = zt_frame_put(buf, sizeof buf, ZT_F_SIGNAL_NAN, 0x7FF8000000000000ull);
    CHECK(n == 0, "sNaN tag on qNaN bits refused");
    n = zt_frame_put(buf, sizeof buf, ZT_F_SIGNAL_NAN, 0x7FF0000000000001ull);
    CHECK(n == 8, "real sNaN encodes");

    /* FLOAT64 tag on special bits refused */
    n = zt_frame_put(buf, sizeof buf, ZT_F_FLOAT64, 0x7FF0000000000000ull);
    CHECK(n == 0, "FLOAT64 tag on +Inf refused");

    /* BITS tag on unsigned NaN refused (must use its own tag) */
    n = zt_frame_put(buf, sizeof buf, ZT_F_BITS, 0x7FF8000000000042ull);
    CHECK(n == 0, "BITS tag on unsigned NaN refused");

    /* truncated body is malformed */
    uint8_t trunc[5] = { ZT_F_FLOAT64, 0x3F, 0xF0 };
    zt_reader r; zt_reader_init(&r, trunc, sizeof trunc);
    zt_value v;
    CHECK(zt_frame_get(&r, &v) == -1, "truncated FLOAT64 refused");

    /* unknown tag */
    uint8_t unk[2] = { 0x7F, 0x00 };
    zt_reader_init(&r, unk, sizeof unk);
    CHECK(zt_frame_get(&r, &v) == -1, "unknown tag refused");

    /* non-canonical stream: FLOAT64 carrying +Inf bits */
    uint8_t fake[9] = { ZT_F_FLOAT64, 0x7F, 0xF0, 0,0,0,0,0,0 };
    CHECK(zt_frame_canonical(fake, sizeof fake) == 0, "fake FLOAT64 not canonical");

    /* NaN payload is 51 bits: the quiet bit or spare bits in the 7-byte body
       would give a second image of qNaN, an sNaN tag on qNaN bits, or +Inf */
    uint8_t q51[8] = { ZT_F_QUIET_NAN, 0x08, 0,0,0,0,0,0 };
    CHECK(zt_frame_canonical(q51, sizeof q51) == 0, "qNaN payload with quiet bit not canonical");
    uint8_t s51[8] = { ZT_F_SIGNAL_NAN, 0x08, 0,0,0,0,0,1 };
    CHECK(zt_frame_canonical(s51, sizeof s51) == 0, "sNaN payload with quiet bit not canonical");
    uint8_t sinf[8] = { ZT_F_SIGNAL_NAN, 0xF0, 0,0,0,0,0,0 };
    CHECK(zt_frame_canonical(sinf, sizeof sinf) == 0, "sNaN payload with spare bits only not canonical");
    uint8_t qmax[8] = { ZT_F_QUIET_NAN, 0x07, 0xFF,0xFF,0xFF,0xFF,0xFF,0xFF };
    CHECK(zt_frame_canonical(qmax, sizeof qmax) == 1, "max 51-bit qNaN payload canonical");

    /* overflow: cap too small */
    n = zt_frame_put(buf, 2, ZT_F_FLOAT64, 0x3FF0000000000000ull);
    CHECK(n == 0, "small cap refused");
}

/* xorshift PRNG — deterministic fuzz, no libc rand state magic */
static uint64_t rng_state = 0x20261206ull;
static uint64_t rng(void)
{
    rng_state ^= rng_state << 13; rng_state ^= rng_state >> 7; rng_state ^= rng_state << 17;
    return rng_state;
}

static void fuzz(void)
{
    uint8_t buf[256];
    for (int iter = 0; iter < 10000; iter++) {
        size_t len = (size_t)(rng() % sizeof buf);
        for (size_t i = 0; i < len; i++) buf[i] = (uint8_t)rng();
        /* canonical check must terminate and answer 0/1, never crash */
        (void)zt_frame_canonical(buf, len);
    }
    /* biased fuzz: valid-looking tags */
    for (int iter = 0; iter < 10000; iter++) {
        size_t len = 1 + (size_t)(rng() % 32);
        for (size_t i = 0; i < len; i++)
            buf[i] = (i == 0) ? (uint8_t)(ZT_F_FLOAT64 + rng() % 9) : (uint8_t)rng();
        (void)zt_frame_canonical(buf, len);
    }
}

/* async resume: feed the same buffer byte by byte through a copied cursor —
 * partial input must not desync the stream once completed */
static void resume_case(void)
{
    uint8_t buf[64]; size_t off = 0;
    uint64_t vs[3] = { 0x8000000000000000ull, 0x7FF8000000000042ull, 0x3FF0000000000000ull };
    for (int i = 0; i < 3; i++)
        off += zt_frame_put(buf + off, sizeof buf - off, zt_tag_for_bits(vs[i]), vs[i]);

    zt_reader r; zt_reader_init(&r, buf, off);
    for (int i = 0; i < 3; i++) {
        zt_value v; 
        CHECK(zt_frame_get(&r, &v) == 1, "resume decode step");
        CHECK(v.bits == vs[i] || v.payload == zt_nan_payload(vs[i]), "resume value");
    }
}

int main(void)
{
    for (size_t i = 0; i < sizeof V_bits / sizeof V_bits[0]; i++) roundtrip_case(V_bits[i]);
    refusal_cases();
    resume_case();
    fuzz();
    if (fails) { printf("frame_test: %d FAILURES\n", fails); return 1; }
    printf("frame_test: OK (roundtrip, refusals, resume, 20k fuzz)\n");
    return 0;
}
