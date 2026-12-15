/* ztframe — ZT-WIRE binary value frame codec. Zero allocation, pure cursor.
 * Every tag fixes its body size: the stream is self-delimiting. */
#include "ztframe.h"
#include "ztrth.h"

/* big-endian store/load — the wire is endian-defined, hosts are not */
static void put_u64(uint8_t *p, uint64_t v)
{
    for (int i = 7; i >= 0; i--) { p[i] = (uint8_t)v; v >>= 8; }
}
static uint64_t get_u64(const uint8_t *p)
{
    uint64_t v = 0;
    for (int i = 0; i < 8; i++) v = (v << 8) | p[i];
    return v;
}
static void put_u56(uint8_t *p, uint64_t v)
{
    for (int i = 6; i >= 0; i--) { p[i] = (uint8_t)v; v >>= 8; }
}
static uint64_t get_u56(const uint8_t *p)
{
    uint64_t v = 0;
    for (int i = 0; i < 7; i++) v = (v << 8) | p[i];
    return v;
}

uint8_t zt_tag_for_bits(uint64_t bits)
{
    switch (zt_class_from_bits(bits)) {
    case ZT_NORMAL:
    case ZT_SUBNORMAL: return ZT_F_FLOAT64;
    case ZT_POS_ZERO:  return ZT_F_POS_ZERO;
    case ZT_NEG_ZERO:  return ZT_F_NEG_ZERO;
    case ZT_POS_INF:   return ZT_F_POS_INF;
    case ZT_NEG_INF:   return ZT_F_NEG_INF;
    case ZT_QUIET_NAN:  return (bits >> 63) ? ZT_F_BITS : ZT_F_QUIET_NAN;
    case ZT_SIGNAL_NAN: return (bits >> 63) ? ZT_F_BITS : ZT_F_SIGNAL_NAN;
    default:            return 0;
    }
}

size_t zt_frame_put(uint8_t *buf, size_t cap, uint8_t tag, uint64_t bits)
{
    /* the encoder refuses non-canonical (tag, bits) pairs */
    if (tag == ZT_F_BOTTOM) { if (bits) return 0; }
    else if (tag != zt_tag_for_bits(bits)) return 0;

    switch (tag) {
    case ZT_F_FLOAT64:
    case ZT_F_BITS:
        if (cap < 9) return 0;
        buf[0] = tag; put_u64(buf + 1, bits); return 9;
    case ZT_F_POS_ZERO:
    case ZT_F_NEG_ZERO:
    case ZT_F_POS_INF:
    case ZT_F_NEG_INF:
    case ZT_F_BOTTOM:
        if (cap < 1) return 0;
        buf[0] = tag; return 1;
    case ZT_F_QUIET_NAN:
    case ZT_F_SIGNAL_NAN: {
        uint64_t p = zt_nan_payload(bits);
        if (tag == ZT_F_SIGNAL_NAN && p == 0) return 0;
        if (cap < 8) return 0;
        buf[0] = tag; put_u56(buf + 1, p); return 8;
    }
    default:
        return 0;
    }
}

void zt_reader_init(zt_reader *r, const uint8_t *buf, size_t len)
{
    r->p = buf; r->end = buf + len;
}

int zt_frame_get(zt_reader *r, zt_value *out)
{
    if (r->p >= r->end) return 0;
    uint8_t tag = *r->p++;
    size_t need;

    switch (tag) {
    case ZT_F_POS_ZERO:   out->tag = tag; out->payload = 0;
                           out->bits = 0x0000000000000000ull; return 1;
    case ZT_F_NEG_ZERO:   out->tag = tag; out->payload = 0;
                           out->bits = 0x8000000000000000ull; return 1;
    case ZT_F_POS_INF:    out->tag = tag; out->payload = 0;
                           out->bits = 0x7FF0000000000000ull; return 1;
    case ZT_F_NEG_INF:    out->tag = tag; out->payload = 0;
                           out->bits = 0xFFF0000000000000ull; return 1;
    case ZT_F_BOTTOM:     out->tag = tag; out->payload = 0;
                           out->bits = 0; return 1;
    case ZT_F_FLOAT64:
    case ZT_F_BITS:
    case ZT_F_QUIET_NAN:
    case ZT_F_SIGNAL_NAN:
        need = (tag == ZT_F_QUIET_NAN || tag == ZT_F_SIGNAL_NAN) ? 7 : 8;
        break;
    default:
        return -1; /* unknown tag */
    }

    if ((size_t)(r->end - r->p) < need) return -1; /* short body */

    if (tag == ZT_F_FLOAT64) {
        uint64_t bits = get_u64(r->p);
        zt_class c = zt_class_from_bits(bits);
        if (c != ZT_NORMAL && c != ZT_SUBNORMAL) return -1; /* canonical */
        r->p += 8;
        out->tag = tag; out->bits = bits; out->payload = 0;
        return 1;
    }
    if (tag == ZT_F_BITS) {
        uint64_t bits = get_u64(r->p);
        if (!zt_is_nan(zt_class_from_bits(bits)) || !(bits >> 63)) return -1;
        r->p += 8;
        out->tag = tag; out->bits = bits; out->payload = 0;
        return 1;
    }

    /* QUIET_NAN / SIGNAL_NAN: 7-byte payload body */
    {
        uint64_t p = get_u56(r->p);
        if (p >> 51) return -1; /* payload is 51 bits: quiet and spare bits must be 0 */
        if (tag == ZT_F_SIGNAL_NAN && p == 0) return -1; /* +Inf bits */
        r->p += 7;
        out->tag = tag;
        out->payload = p;
        out->bits = (tag == ZT_F_QUIET_NAN ? 0x7FF8000000000000ull
                                           : 0x7FF0000000000000ull) | p;
        return 1;
    }
}

int zt_frame_canonical(const uint8_t *buf, size_t len)
{
    zt_reader r; zt_reader_init(&r, buf, len);
    zt_value v;
    int rc;
    while ((rc = zt_frame_get(&r, &v)) == 1) { }
    return rc == 0;
}
