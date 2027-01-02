/* DXBC is a header, a list of chunk offsets, and the chunks: a tag, a size in
 * bytes, the data. The prepass shaders have exactly three chunks: inputs (ISGN),
 * outputs (OSGN) and instructions (SHEX). Everything is a multiple of 4 bytes. */
#include "shader.h"
#include <stdlib.h>
#include <string.h>

#define TAG(a, b, c, d) ((uint32_t)(a) | (uint32_t)(b) << 8 | (uint32_t)(c) << 16 | (uint32_t)(d) << 24)
#define HEADER_WORDS 8 /* tag, checksum (4), version, size in bytes, number of chunks */
#define CHUNKS 3
#define ENTRY_WORDS 6 /* signature entry: name, index, system value, type, register, masks */

#define OP_DCL_TEMPS 0x02000068
#define OP_RET 0x0100003e
#define HALF 0x3f000000
#define MINUS_HALF 0xbf000000
#define QUARTER 0x3e800000

/* Constants of the last step of each prepass shader: o0.zw = (position - previous position) * 0.25 + 0.5. */
static const uint32_t ENCODE_MOTION[] = {
    0x4002, 0, 0, QUARTER, QUARTER, 0x4002, 0, 0, HALF, HALF
};
/* Operand cb1[40].w: strength of the blurred foreground. */
static const uint32_t FOREGROUND_STRENGTH[] = { 0x0020803a, 1, 40 };

typedef struct { const uint32_t *data; uint32_t words; } Chunk;

uint64_t shader_hash(const void *code, size_t size)
{
    uint64_t h = 1469598103934665603ull;
    for (size_t i = 0; i < size; i++)
        h = (h ^ ((const uint8_t *)code)[i]) * 1099511628211ull;
    return h;
}

static Chunk find_chunk(const uint32_t *code, size_t words, uint32_t tag)
{
    if (words < HEADER_WORDS || code[0] != TAG('D', 'X', 'B', 'C') || code[7] > words - HEADER_WORDS)
        return (Chunk){ 0 };
    for (uint32_t i = 0; i < code[7]; i++) {
        uint32_t at = code[HEADER_WORDS + i] / 4;
        if (at + 2 <= words && code[at] == tag && code[at + 1] / 4 <= words - at - 2)
            return (Chunk){ code + at + 2, code[at + 1] / 4 };
    }
    return (Chunk){ 0 };
}

static int contains(Chunk c, const uint32_t *pattern, uint32_t words)
{
    for (uint32_t i = 0; i + words <= c.words; i++)
        if (!memcmp(c.data + i, pattern, words * 4))
            return 1;
    return 0;
}

int shader_applies_blur(const void *code, size_t size)
{
    return contains(find_chunk(code, size / 4, TAG('S', 'H', 'E', 'X')), FOREGROUND_STRENGTH, 3);
}

/* Register of an input, or -1. */
static int input_register(Chunk isgn, const char *name, uint32_t index)
{
    size_t bytes = isgn.words * 4, length = strlen(name) + 1;
    for (uint32_t i = 0; isgn.words >= 2 && i < isgn.data[0] && 2 + (i + 1) * ENTRY_WORDS <= isgn.words; i++) {
        const uint32_t *e = isgn.data + 2 + i * ENTRY_WORDS;
        if (e[1] == index && e[0] + length <= bytes && !memcmp((const char *)isgn.data + e[0], name, length))
            return (int)e[4];
    }
    return -1;
}

/* MD5 of the code after the checksum, with the padding of DXBC: the length in
 * bits is at the start of the last block, and a changed length is at its end. */
static void md5_block(uint32_t s[4], const uint32_t m[16])
{
    static const uint8_t ROTATE[4][4] = { { 7, 12, 17, 22 }, { 5, 9, 14, 20 }, { 4, 11, 16, 23 }, { 6, 10, 15, 21 } };
    static const uint32_t K[64] = {
        0xd76aa478, 0xe8c7b756, 0x242070db, 0xc1bdceee, 0xf57c0faf, 0x4787c62a, 0xa8304613, 0xfd469501,
        0x698098d8, 0x8b44f7af, 0xffff5bb1, 0x895cd7be, 0x6b901122, 0xfd987193, 0xa679438e, 0x49b40821,
        0xf61e2562, 0xc040b340, 0x265e5a51, 0xe9b6c7aa, 0xd62f105d, 0x02441453, 0xd8a1e681, 0xe7d3fbc8,
        0x21e1cde6, 0xc33707d6, 0xf4d50d87, 0x455a14ed, 0xa9e3e905, 0xfcefa3f8, 0x676f02d9, 0x8d2a4c8a,
        0xfffa3942, 0x8771f681, 0x6d9d6122, 0xfde5380c, 0xa4beea44, 0x4bdecfa9, 0xf6bb4b60, 0xbebfbc70,
        0x289b7ec6, 0xeaa127fa, 0xd4ef3085, 0x04881d05, 0xd9d4d039, 0xe6db99e5, 0x1fa27cf8, 0xc4ac5665,
        0xf4292244, 0x432aff97, 0xab9423a7, 0xfc93a039, 0x655b59c3, 0x8f0ccc92, 0xffeff47d, 0x85845dd1,
        0x6fa87e4f, 0xfe2ce6e0, 0xa3014314, 0x4e0811a1, 0xf7537e82, 0xbd3af235, 0x2ad7d2bb, 0xeb86d391,
    };
    uint32_t a = s[0], b = s[1], c = s[2], d = s[3];
    for (uint32_t i = 0; i < 64; i++) {
        uint32_t f, g, r = ROTATE[i / 16][i % 4];
        switch (i / 16) {
        case 0: f = (b & c) | (~b & d); g = i; break;
        case 1: f = (d & b) | (~d & c); g = (5 * i + 1) % 16; break;
        case 2: f = b ^ c ^ d; g = (3 * i + 5) % 16; break;
        default: f = c ^ (b | ~d); g = 7 * i % 16; break;
        }
        f += a + K[i] + m[g];
        a = d;
        d = c;
        c = b;
        b += f << r | f >> (32 - r);
    }
    s[0] += a;
    s[1] += b;
    s[2] += c;
    s[3] += d;
}

static void update_checksum(uint32_t *code, uint32_t words)
{
    const uint32_t *p = code + 5;
    uint32_t n = words - 5, bits = n * 32, block[16] = { 0 };
    uint32_t s[4] = { 0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476 };
    for (; n >= 16; n -= 16, p += 16)
        md5_block(s, p);
    if (n >= 14) {
        memcpy(block, p, n * 4);
        block[n] = 0x80;
        md5_block(s, block);
        memset(block, 0, sizeof block);
    } else {
        memcpy(block + 1, p, n * 4);
        block[1 + n] = 0x80;
    }
    block[0] = bits;
    block[15] = bits >> 2 | 1;
    md5_block(s, block);
    memcpy(code + 1, s, sizeof s);
}

static uint32_t *put(uint32_t *to, const uint32_t *from, size_t words)
{
    memcpy(to, from, words * 4);
    return to + words;
}

void *shader_add_motion(const void *code, size_t size, size_t *out_size)
{
    const uint32_t *in = code;
    Chunk isgn = find_chunk(in, size / 4, TAG('I', 'S', 'G', 'N'));
    Chunk osgn = find_chunk(in, size / 4, TAG('O', 'S', 'G', 'N'));
    Chunk shex = find_chunk(in, size / 4, TAG('S', 'H', 'E', 'X'));
    int prev = input_register(isgn, "TEXCOORD", 9), pos = input_register(isgn, "SV_Position", 0);

    if (!contains(shex, ENCODE_MOTION, sizeof ENCODE_MOTION / 4) || prev < 0 || pos < 0 || in[7] != CHUNKS ||
        osgn.words < 2 + ENTRY_WORDS || shex.data[shex.words - 1] != OP_RET)
        return NULL;
    uint32_t temps_at = 2; /* after the version and the length */
    while (temps_at < shex.words && shex.data[temps_at] != OP_DCL_TEMPS) {
        uint32_t length = shex.data[temps_at] >> 24 & 127;
        if (!length)
            return NULL;
        temps_at += length;
    }
    if (temps_at + 2 >= shex.words)
        return NULL;

    uint32_t t = shex.data[temps_at + 1]; /* first free temporary register */
    const uint32_t declare[] = {
        0x04000059, 0x00208e46, CB_MOD, 2,  /* dcl_constantBuffer cb13[2] */
        0x03000065, 0x00102032, MOTION_SLOT, /* dcl_output o2.xy */
        OP_DCL_TEMPS, t + 1,
    };
    const uint32_t write_motion[] = {
        /* div t.xy, prev.xyxx, prev.zzzz */
        0x0700000e, 0x00100032, t, 0x00101046, (uint32_t)prev, 0x00101aa6, (uint32_t)prev,
        /* mad t.xy, t.xyxx, l(0.5, -0.5, 0, 0), l(0.5, 0.5, 0, 0) */
        0x0f000032, 0x00100032, t, 0x00100046, t, 0x4002, HALF, MINUS_HALF, 0, 0, 0x4002, HALF, HALF, 0, 0,
        /* add t.zw, pos.xxxy, -jitter.xxxy */
        0x09000000, 0x001000c2, t, 0x00101406, (uint32_t)pos, 0x80208406, 0x41, CB_MOD, 0,
        /* mad o2.xy, -t.zwzz, texel, t.xyxx */
        0x0b000032, 0x00102032, MOTION_SLOT, 0x80100ae6, 0x41, t, 0x00208ae6, CB_MOD, 0, 0x00100046, t,
    };
    uint32_t osgn_words = osgn.words + ENTRY_WORDS;
    uint32_t shex_words = shex.words - 2 + (uint32_t)(sizeof declare + sizeof write_motion) / 4;
    uint32_t words = HEADER_WORDS + CHUNKS + 3 * 2 + isgn.words + osgn_words + shex_words;
    uint32_t *out = malloc(words * 4), *p = out;
    if (!out)
        return NULL;

    p = put(p, in, HEADER_WORDS);
    out[6] = words * 4;
    *p++ = (HEADER_WORDS + CHUNKS) * 4;
    *p++ = out[8] + (2 + isgn.words) * 4;
    *p++ = out[9] + (2 + osgn_words) * 4;

    *p++ = TAG('I', 'S', 'G', 'N');
    *p++ = isgn.words * 4;
    p = put(p, isgn.data, isgn.words);

    /* The new entry moves the names. */
    *p++ = TAG('O', 'S', 'G', 'N');
    *p++ = osgn_words * 4;
    uint32_t count = osgn.data[0], *entries = p + 2;
    p = put(p, osgn.data, 2 + count * ENTRY_WORDS);
    entries[-2] = count + 1;
    for (uint32_t i = 0; i < count; i++)
        entries[i * ENTRY_WORDS] += ENTRY_WORDS * 4;
    p = put(p, entries, ENTRY_WORDS);
    p[-5] = MOTION_SLOT;
    p[-2] = MOTION_SLOT;
    p[-1] = 0x0c03; /* writes xy, not zw */
    p = put(p, osgn.data + 2 + count * ENTRY_WORDS, osgn.words - 2 - count * ENTRY_WORDS);

    *p++ = TAG('S', 'H', 'E', 'X');
    *p++ = shex_words * 4;
    uint32_t *version = p;
    p = put(p, shex.data, temps_at);
    version[1] = shex_words;
    p = put(p, declare, sizeof declare / 4);
    p = put(p, shex.data + temps_at + 2, shex.words - temps_at - 3);
    p = put(p, write_motion, sizeof write_motion / 4);
    *p++ = OP_RET;

    update_checksum(out, words);
    *out_size = words * 4;
    return out;
}
