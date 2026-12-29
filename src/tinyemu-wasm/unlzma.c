/*
 * Minimal standalone LZMA1 (.lzma alone format) decoder for WebAssembly.
 * Compiled with emcc to standalone unlzma.wasm (~4 KB).
 * Header: 5-byte props (lc/lp/pb + 4-byte LE dictSize) + 8-byte LE outSize.
 */
#include <stdint.h>
#include <stddef.h>

#define kNumTopBits 24
#define kTopValue (1u << kNumTopBits)
#define kNumBitModelTotalBits 11
#define kBitModelTotal (1u << kNumBitModelTotalBits)
#define kNumMoveBits 5

#define kNumStates 12
#define kNumLenToPosStates 4
#define kNumPosSlotBits 6
#define kStartPosModelIndex 4
#define kEndPosModelIndex 14
#define kNumFullDistances (1u << (kEndPosModelIndex >> 1))
#define kNumAlignBits 4
#define kAlignTableSize (1u << kAlignTableSizeShift)
#define kAlignTableSizeShift 4
#define kMatchMinLen 2
#define kNumPosBitsMax 4
#define kNumPosStatesMax (1u << kNumPosBitsMax)
#define kLenNumLowBits 3
#define kLenNumMidBits 3
#define kLenNumHighBits 8
#define kLenNumLowSymbols (1u << kLenNumLowBits)
#define kLenNumMidSymbols (1u << kLenNumMidBits)
#define kLenNumHighSymbols (1u << kLenNumHighBits)

typedef uint16_t Prob;

typedef struct {
    const uint8_t *src;
    const uint8_t *src_end;
    uint32_t range;
    uint32_t code;
} RC;

static inline uint8_t rc_byte(RC *rc) {
    return (rc->src < rc->src_end) ? *rc->src++ : 0;
}

static inline void rc_norm(RC *rc) {
    if (rc->range < kTopValue) {
        rc->range <<= 8;
        rc->code = (rc->code << 8) | rc_byte(rc);
    }
}

static int rc_bit(RC *rc, Prob *p) {
    rc_norm(rc);
    uint32_t bound = (rc->range >> kNumBitModelTotalBits) * (*p);
    if (rc->code < bound) {
        rc->range = bound;
        *p = (Prob)(*p + ((kBitModelTotal - *p) >> kNumMoveBits));
        return 0;
    } else {
        rc->range -= bound;
        rc->code -= bound;
        *p = (Prob)(*p - (*p >> kNumMoveBits));
        return 1;
    }
}

static uint32_t rc_direct(RC *rc, int num_bits) {
    uint32_t res = 0;
    for (int i = 0; i < num_bits; i++) {
        rc_norm(rc);
        rc->range >>= 1;
        res <<= 1;
        if (rc->code >= rc->range) {
            rc->code -= rc->range;
            res |= 1;
        }
    }
    return res;
}

static uint32_t rc_tree(RC *rc, Prob *probs, int num_bits) {
    uint32_t m = 1;
    for (int i = 0; i < num_bits; i++) {
        m = (m << 1) | (uint32_t)rc_bit(rc, &probs[m]);
    }
    return m - (1u << num_bits);
}

static uint32_t rc_tree_rev(RC *rc, Prob *probs, int num_bits) {
    uint32_t m = 1, sym = 0;
    for (int i = 0; i < num_bits; i++) {
        int b = rc_bit(rc, &probs[m]);
        m = (m << 1) | (uint32_t)b;
        sym |= ((uint32_t)b << i);
    }
    return sym;
}

typedef struct {
    Prob choice;
    Prob choice2;
    Prob low[kNumPosStatesMax][kLenNumLowSymbols];
    Prob mid[kNumPosStatesMax][kLenNumMidSymbols];
    Prob high[kLenNumHighSymbols];
} LenDec;

static uint32_t decode_len(RC *rc, LenDec *ld, uint32_t pos_state) {
    if (rc_bit(rc, &ld->choice) == 0)
        return rc_tree(rc, ld->low[pos_state], kLenNumLowBits);
    if (rc_bit(rc, &ld->choice2) == 0)
        return kLenNumLowSymbols + rc_tree(rc, ld->mid[pos_state], kLenNumMidBits);
    return kLenNumLowSymbols + kLenNumMidSymbols + rc_tree(rc, ld->high, kLenNumHighBits);
}

/* Probability arrays placed in static BSS (keeps Wasm file tiny) */
#define MAX_LC_LP 4
static Prob p_is_match[kNumStates][kNumPosStatesMax];
static Prob p_is_rep[kNumStates];
static Prob p_is_rep_g0[kNumStates];
static Prob p_is_rep_g1[kNumStates];
static Prob p_is_rep_g2[kNumStates];
static Prob p_is_rep0_long[kNumStates][kNumPosStatesMax];
static Prob p_pos_slot[kNumLenToPosStates][1u << kNumPosSlotBits];
static Prob p_spec_pos[kNumFullDistances - kEndPosModelIndex + 1];
static Prob p_align[1u << kNumAlignBits];
static Prob p_literal[(1u << MAX_LC_LP) * 0x300];
static LenDec p_len_dec, p_rep_len_dec;

static void init_probs(Prob *p, size_t count) {
    for (size_t i = 0; i < count; i++) p[i] = kBitModelTotal >> 1;
}

/* Simple bump allocator for JS host to place input/output buffers */
extern unsigned char __heap_base;

void *unlzma_get_heap_base(void) {
    return &__heap_base;
}

/* Read expected uncompressed size from 13-byte .lzma header (returns 0xFFFFFFFF on invalid) */
uint32_t unlzma_get_size(const uint8_t *src, uint32_t src_len) {
    if (src_len < 13) return 0xFFFFFFFFu;
    uint64_t sz = 0;
    for (int i = 0; i < 8; i++) sz |= ((uint64_t)src[5 + i]) << (i * 8);
    if (sz > 0x10000000u) return 0xFFFFFFFFu;
    return (uint32_t)sz;
}

/* Returns uncompressed byte count on success, or negative error code. */
int32_t unlzma_decode(const uint8_t *src, uint32_t src_len,
                      uint8_t *dst, uint32_t dst_cap) {
    if (src_len < 18) return -1;
    uint8_t prop = src[0];
    if (prop >= 9 * 5 * 5) return -2;
    uint32_t lc = prop % 9;
    prop /= 9;
    uint32_t lp = prop % 5;
    uint32_t pb = prop / 5;
    if (lc + lp > MAX_LC_LP || pb > kNumPosBitsMax) return -3;

    uint64_t out_size = 0;
    for (int i = 0; i < 8; i++) out_size |= ((uint64_t)src[5 + i]) << (i * 8);
    int has_size = (out_size != 0xFFFFFFFFFFFFFFFFULL);
    if (has_size && out_size > dst_cap) return -4;

    /* Initialize probability tables */
    init_probs(&p_is_match[0][0], sizeof(p_is_match) / sizeof(Prob));
    init_probs(p_is_rep, sizeof(p_is_rep) / sizeof(Prob));
    init_probs(p_is_rep_g0, sizeof(p_is_rep_g0) / sizeof(Prob));
    init_probs(p_is_rep_g1, sizeof(p_is_rep_g1) / sizeof(Prob));
    init_probs(p_is_rep_g2, sizeof(p_is_rep_g2) / sizeof(Prob));
    init_probs(&p_is_rep0_long[0][0], sizeof(p_is_rep0_long) / sizeof(Prob));
    init_probs(&p_pos_slot[0][0], sizeof(p_pos_slot) / sizeof(Prob));
    init_probs(p_spec_pos, sizeof(p_spec_pos) / sizeof(Prob));
    init_probs(p_align, sizeof(p_align) / sizeof(Prob));
    init_probs(p_literal, (size_t)(1u << (lc + lp)) * 0x300);
    p_len_dec.choice = p_len_dec.choice2 = kBitModelTotal >> 1;
    init_probs(&p_len_dec.low[0][0], sizeof(p_len_dec.low) / sizeof(Prob));
    init_probs(&p_len_dec.mid[0][0], sizeof(p_len_dec.mid) / sizeof(Prob));
    init_probs(p_len_dec.high, sizeof(p_len_dec.high) / sizeof(Prob));
    p_rep_len_dec.choice = p_rep_len_dec.choice2 = kBitModelTotal >> 1;
    init_probs(&p_rep_len_dec.low[0][0], sizeof(p_rep_len_dec.low) / sizeof(Prob));
    init_probs(&p_rep_len_dec.mid[0][0], sizeof(p_rep_len_dec.mid) / sizeof(Prob));
    init_probs(p_rep_len_dec.high, sizeof(p_rep_len_dec.high) / sizeof(Prob));

    RC rc;
    rc.src = src + 13;
    rc.src_end = src + src_len;
    rc.range = 0xFFFFFFFFu;
    rc.code = 0;
    rc_byte(&rc); /* first byte is ignored (0x00) */
    for (int i = 0; i < 4; i++) rc.code = (rc.code << 8) | rc_byte(&rc);

    uint32_t state = 0;
    uint32_t rep0 = 0, rep1 = 0, rep2 = 0, rep3 = 0;
    uint32_t pos_mask = (1u << pb) - 1;
    uint32_t lp_mask = (1u << lp) - 1;
    uint32_t pos = 0;
    uint8_t prev_byte = 0;

    while (!has_size || pos < out_size) {
        uint32_t pos_state = pos & pos_mask;
        if (rc_bit(&rc, &p_is_match[state][pos_state]) == 0) {
            uint32_t lit_state = ((pos & lp_mask) << lc) + (prev_byte >> (8 - lc));
            Prob *probs = p_literal + (lit_state * 0x300);
            uint32_t sym = 1;
            if (state >= 7) {
                if (rep0 >= pos) return -5;
                uint32_t match_byte = dst[pos - rep0 - 1];
                while (sym < 0x100) {
                    uint32_t match_bit = (match_byte >> 7) & 1;
                    match_byte <<= 1;
                    int b = rc_bit(&rc, &probs[((1 + match_bit) << 8) + sym]);
                    sym = (sym << 1) | (uint32_t)b;
                    if (match_bit != (uint32_t)b) break;
                }
            }
            while (sym < 0x100) {
                sym = (sym << 1) | (uint32_t)rc_bit(&rc, &probs[sym]);
            }
            if (pos >= dst_cap) return -6;
            prev_byte = (uint8_t)(sym & 0xFF);
            dst[pos++] = prev_byte;
            if (state < 4) state = 0;
            else if (state < 10) state -= 3;
            else state -= 6;
        } else {
            uint32_t len;
            if (rc_bit(&rc, &p_is_rep[state]) == 1) {
                if (rc_bit(&rc, &p_is_rep_g0[state]) == 0) {
                    if (rc_bit(&rc, &p_is_rep0_long[state][pos_state]) == 0) {
                        state = (state < 7) ? 9 : 11;
                        if (rep0 >= pos || pos >= dst_cap) return -7;
                        prev_byte = dst[pos - rep0 - 1];
                        dst[pos++] = prev_byte;
                        continue;
                    }
                } else {
                    uint32_t dist;
                    if (rc_bit(&rc, &p_is_rep_g1[state]) == 0) {
                        dist = rep1;
                    } else {
                        if (rc_bit(&rc, &p_is_rep_g2[state]) == 0) {
                            dist = rep2;
                        } else {
                            dist = rep3;
                            rep3 = rep2;
                        }
                        rep2 = rep1;
                    }
                    rep1 = rep0;
                    rep0 = dist;
                }
                len = decode_len(&rc, &p_rep_len_dec, pos_state) + kMatchMinLen;
                state = (state < 7) ? 8 : 11;
            } else {
                rep3 = rep2;
                rep2 = rep1;
                rep1 = rep0;
                len = decode_len(&rc, &p_len_dec, pos_state) + kMatchMinLen;
                state = (state < 7) ? 7 : 10;
                uint32_t len_to_pos = len - kMatchMinLen;
                if (len_to_pos >= kNumLenToPosStates) len_to_pos = kNumLenToPosStates - 1;
                uint32_t pos_slot = rc_tree(&rc, p_pos_slot[len_to_pos], kNumPosSlotBits);
                if (pos_slot >= kStartPosModelIndex) {
                    int num_direct = (int)((pos_slot >> 1) - 1);
                    uint32_t dist = (2u | (pos_slot & 1u)) << num_direct;
                    if (pos_slot < kEndPosModelIndex) {
                        uint32_t base = dist - pos_slot;
                        dist += rc_tree_rev(&rc, p_spec_pos + base - 1, num_direct);
                    } else {
                        dist += rc_direct(&rc, num_direct - kNumAlignBits) << kNumAlignBits;
                        dist += rc_tree_rev(&rc, p_align, kNumAlignBits);
                    }
                    rep0 = dist;
                } else {
                    rep0 = pos_slot;
                }
                if (rep0 == 0xFFFFFFFFu) {
                    break; /* end-of-stream marker */
                }
            }
            if (rep0 >= pos) return -8;
            for (uint32_t i = 0; i < len; i++) {
                if (pos >= dst_cap) return -9;
                prev_byte = dst[pos - rep0 - 1];
                dst[pos++] = prev_byte;
            }
        }
    }
    return (int32_t)pos;
}
