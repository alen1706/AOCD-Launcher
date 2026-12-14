// lime_decrypt.h — Capcom DSSS/Lime save-file decryption (decrypt-only)
// Ported from LimebrellaSharp (MIT license, Michał Gębicki)
// https://github.com/mi5hmash/LimebrellaSharp
//
// Usage:
//   std::vector<uint8_t> raw = readFile("data000.bin");
//   auto dec = lime::Decrypt(raw, steamAccountId);
//   if (!dec.empty()) { /* dec is decrypted save data */ }

#pragma once
#include <cstdint>
#include <cstring>
#include <vector>
#include <array>
#include <algorithm>

namespace lime {

// ─── constants ────────────────────────────────────────────────────────
static constexpr int CC = 32;             // container capacity in uint64s
static constexpr int SEG_DATA  = 0x1000;  // 4096 bytes per segment
static constexpr int KEY_BANKS = 4;
static constexpr int BANK_N    = 8;       // ulongs per header / key fragment
static constexpr uint8_t KEY_TYPE = 0x14;
static constexpr int CHECKSUM_CC = 25;    // checksum container capacity in ulongs

// Private keys (decoded from base64)
static constexpr uint64_t PK1[4] = {
    0x25B7A072B96F3BF3ULL, 0x82E12918395CE415ULL,
    0x44D3640ADC9B8AADULL, 0x173786AB10C8794DULL
};
static constexpr uint64_t PK2[4] = {
    0x92DBD0395CB79DF9ULL, 0xC170948C1CAE720AULL,
    0xA269B2056E4DC556ULL, 0x0B9BC35588643CA6ULL
};
static constexpr uint64_t PK3[4] = {
    0xC568CEFC4A546FE6ULL, 0x8575277BA0B907EFULL,
    0x31E87613B61D4A34ULL, 0x15F7445FBD9F3BF7ULL
};

// Keccak round constants (Limerousel = Keccak-f[1600])
static constexpr uint64_t KECCAK_RC[24] = {
    0x0000000000000001ULL, 0x0000000000008082ULL,
    0x800000000000808AULL, 0x8000000080008000ULL,
    0x000000000000808BULL, 0x0000000080000001ULL,
    0x8000000080008081ULL, 0x8000000000008009ULL,
    0x000000000000008AULL, 0x0000000000000088ULL,
    0x0000000080008009ULL, 0x000000008000000AULL,
    0x000000008000808BULL, 0x800000000000008BULL,
    0x8000000000008089ULL, 0x8000000000008003ULL,
    0x8000000000008002ULL, 0x8000000000000080ULL,
    0x000000000000800AULL, 0x800000008000000AULL,
    0x8000000080008081ULL, 0x8000000000008080ULL,
    0x0000000080000001ULL, 0x8000000080008008ULL
};
static constexpr uint8_t KECCAK_ROT[24] = {
    1,3,6,10,15,21,28,36,45,55,2,14,27,41,56,8,25,43,62,18,39,61,20,44
};
static constexpr uint8_t KECCAK_POS[24] = {
    10,7,11,17,18,3,5,16,8,21,24,4,15,23,19,13,12,2,20,14,22,9,6,1
};

// AES S-box
static constexpr uint8_t SBOX[256] = {
    0x63,0x7c,0x77,0x7b,0xf2,0x6b,0x6f,0xc5,0x30,0x01,0x67,0x2b,0xfe,0xd7,0xab,0x76,
    0xca,0x82,0xc9,0x7d,0xfa,0x59,0x47,0xf0,0xad,0xd4,0xa2,0xaf,0x9c,0xa4,0x72,0xc0,
    0xb7,0xfd,0x93,0x26,0x36,0x3f,0xf7,0xcc,0x34,0xa5,0xe5,0xf1,0x71,0xd8,0x31,0x15,
    0x04,0xc7,0x23,0xc3,0x18,0x96,0x05,0x9a,0x07,0x12,0x80,0xe2,0xeb,0x27,0xb2,0x75,
    0x09,0x83,0x2c,0x1a,0x1b,0x6e,0x5a,0xa0,0x52,0x3b,0xd6,0xb3,0x29,0xe3,0x2f,0x84,
    0x53,0xd1,0x00,0xed,0x20,0xfc,0xb1,0x5b,0x6a,0xcb,0xbe,0x39,0x4a,0x4c,0x58,0xcf,
    0xd0,0xef,0xaa,0xfb,0x43,0x4d,0x33,0x85,0x45,0xf9,0x02,0x7f,0x50,0x3c,0x9f,0xa8,
    0x51,0xa3,0x40,0x8f,0x92,0x9d,0x38,0xf5,0xbc,0xb6,0xda,0x21,0x10,0xff,0xf3,0xd2,
    0xcd,0x0c,0x13,0xec,0x5f,0x97,0x44,0x17,0xc4,0xa7,0x7e,0x3d,0x64,0x5d,0x19,0x73,
    0x60,0x81,0x4f,0xdc,0x22,0x2a,0x90,0x88,0x46,0xee,0xb8,0x14,0xde,0x5e,0x0b,0xdb,
    0xe0,0x32,0x3a,0x0a,0x49,0x06,0x24,0x5c,0xc2,0xd3,0xac,0x62,0x91,0x95,0xe4,0x79,
    0xe7,0xc8,0x37,0x6d,0x8d,0xd5,0x4e,0xa9,0x6c,0x56,0xf4,0xea,0x65,0x7a,0xae,0x08,
    0xba,0x78,0x25,0x2e,0x1c,0xa6,0xb4,0xc6,0xe8,0xdd,0x74,0x1f,0x4b,0xbd,0x8b,0x8a,
    0x70,0x3e,0xb5,0x66,0x48,0x03,0xf6,0x0e,0x61,0x35,0x57,0xb9,0x86,0xc1,0x1d,0x9e,
    0xe1,0xf8,0x98,0x11,0x69,0xd9,0x8e,0x94,0x9b,0x1e,0x87,0xe9,0xce,0x55,0x28,0xdf,
    0x8c,0xa1,0x89,0x0d,0xbf,0xe6,0x42,0x68,0x41,0x99,0x2d,0x0f,0xb0,0x54,0xbb,0x16
};

// ─── types ────────────────────────────────────────────────────────────
using Con = std::array<uint64_t, CC>; // bignum container

// ─── container helpers ────────────────────────────────────────────────
inline void ConClear(Con& c) { c.fill(0); }

inline void ConSet(Con& c, uint64_t val, int pos = 0) {
    c.fill(0);
    c[pos] = val;
}

inline void ConSet(Con& c, const uint64_t* src, int n) {
    c.fill(0);
    for (int i = 0; i < n; i++) c[i] = src[i];
}

inline int LastNonZero(const Con& c) {
    for (int i = CC; i > 0; i--)
        if (c[i-1] != 0) return i;
    return 0;
}

inline bool MsbSet64(uint64_t v) { return (v & 0x8000000000000000ULL) != 0; }

inline bool ReverseOrderedLess(const Con& a, const Con& b) {
    for (int i = CC; i > 0; i--) {
        if (a[i-1] < b[i-1]) return true;
        if (a[i-1] > b[i-1]) return false;
    }
    return false;
}

// 128-bit multiply helpers
inline uint64_t MulHigh(uint64_t l, uint64_t r) {
    uint64_t l0 = (uint32_t)l, l1 = l >> 32;
    uint64_t r0 = (uint32_t)r, r1 = r >> 32;
    uint64_t p11 = l1 * r1;
    uint64_t p01 = l0 * r1;
    uint64_t p10 = l1 * r0;
    uint64_t p00 = l0 * r0;
    uint64_t mid = p10 + (p00 >> 32) + (uint32_t)p01;
    return p11 + (mid >> 32) + (p01 >> 32);
}

inline uint64_t MulLow(uint64_t l, uint64_t r) { return l * r; }

inline uint64_t RotL64(uint64_t v, int n) {
    n &= 63;
    return (v << n) | (v >> (64 - n));
}

inline int RootDegree(uint64_t r, int step) {
    int idx = 0;
    do { idx++; r >>= step; } while (r != 0);
    return idx;
}

// ─── bignum arithmetic ────────────────────────────────────────────────
inline void SubContainers(Con& a, const Con& b) {
    uint8_t tA = 0, tB = 0;
    for (int i = 0; i < CC; i++) {
        uint8_t t0 = tA | tB;
        uint64_t nv = a[i] - b[i] - t0;
        tA = (a[i] == nv) ? t0 : 0;
        tB = (a[i] < nv) ? 1 : 0;
        a[i] = nv;
    }
}

inline void AddContainers(Con& a, const Con& b) {
    uint8_t tA = 0, tB = 0;
    for (int i = 0; i < CC; i++) {
        uint8_t t0 = tA | tB;
        uint64_t nv = a[i] + b[i] + t0;
        tA = (b[i] == nv) ? t0 : 0;
        tB = (nv < b[i]) ? 1 : 0;
        a[i] = nv;
    }
}

inline void HandleOverflow(Con& a, Con& tmp) {
    ConSet(tmp, 1ULL);
    SubContainers(a, tmp);
    for (int i = 0; i < CC - 2; i++)
        a[i] = ~a[i] & 0xFFFFFFFFFFFFFFFFULL;
    for (int i = CC - 2; i < CC; i++)
        a[i] = ~a[i];
}

// EncryptionSecond: big left-shift
inline void EncSecond(Con& d, int bits) {
    int div = bits >> 6;
    int rem = bits & 0x3F;
    if (rem != 0) {
        if (div != CC && div != CC - 1) {
            int cur = CC;
            for (int i = CC - div; i > 1; i--, cur--) {
                d[cur-1] = d[i-1] << rem;
                d[cur-1] |= d[i-2] >> (64 - rem);
            }
        }
        d[div] = d[0] << rem;
    } else if (div != 0) {
        int cur = CC - div;
        if (div != CC) {
            for (int i = CC; cur > 0; i--, cur--)
                d[i-1] = d[cur-1];
        }
    }
    if (div == 0) return;
    for (int i = div; i > 0; i--)
        d[div - i] = 0;
}

// EncryptionFirst: big multiplication with overflow handling
inline void EncFirst(Con& a, const Con& bIn) {
    int aLen = LastNonZero(a);
    if (aLen == 0) return;
    int bLen = LastNonZero(bIn);
    if (bLen == 0) { ConClear(a); return; }

    Con result; ConClear(result);
    Con lb; lb = bIn;

    while (true) {
        bool ovSwitch = false;
        if (MsbSet64(a[CC-1])) {
            ovSwitch ^= true;
            Con tmp; HandleOverflow(a, tmp);
            aLen = LastNonZero(a);
        }
        if (MsbSet64(lb[CC-1])) {
            ovSwitch ^= true;
            Con tmp; HandleOverflow(lb, tmp);
            bLen = LastNonZero(lb);
            if (bLen == 0) break;
        }
        ConClear(result);
        if (aLen > 0) {
            for (int y = 0; y < aLen; y++) {
                uint64_t salt = 0;
                if (bLen > 0) {
                    uint64_t fp = a[y];
                    for (int i = 0; i < bLen; i++) {
                        uint64_t lo = MulLow(fp, lb[i]);
                        uint64_t hi = MulHigh(fp, lb[i]);
                        uint64_t basis = lo + salt;
                        if (basis < salt) hi++;
                        uint64_t res = basis + result[y + i];
                        if (res < basis) hi++;
                        result[y + i] = res;
                        salt = hi;
                    }
                }
                result[bLen + y] = salt;
            }
        }
        if (ovSwitch) break;
        a = result;
        return;
    }
    ConClear(a);
    SubContainers(a, result);
}

// Limeghetti: big division/modulus
inline void Limeghetti(Con& a, const Con& bIn) {
    int aLen = LastNonZero(a);
    if (aLen == 0) return;
    int bLen = LastNonZero(bIn);
    if (bLen == 0) { ConClear(a); return; }

    Con lb; lb = bIn;
    Con lc, ld, le, result;
    ConClear(result);

    while (true) {
        if (MsbSet64(a[CC-1])) HandleOverflow(a, lc);
        if (MsbSet64(lb[CC-1])) HandleOverflow(lb, lc);

        if (MsbSet64(a[CC-1])) {
            if (!MsbSet64(lb[CC-1])) goto order66;
            if (ReverseOrderedLess(a, lb)) goto order66;
        } else if (!MsbSet64(lb[CC-1])) {
            if (ReverseOrderedLess(a, lb)) goto order66;
        }

        int lbLen = LastNonZero(lb);
        int laLen;
        int rootDeg = (lbLen == 0) ? 0 : RootDegree(lb[lbLen-1], 1);
        int bits = 32 - (rootDeg & 0x1F);

        EncSecond(a, bits);
        EncSecond(lb, bits);
        lbLen = LastNonZero(lb);

        uint64_t lastA = a[CC-1];
        uint64_t lastB = a[CC-1];

        if (lbLen > 0) {
            int tinyB = 2 * lbLen - 1;
            uint64_t lastQB = lb[lbLen-1] >> 32;
            if (lastQB == 0) { tinyB--; lastQB = lb[lbLen-1]; }

            while (true) {
                lastA = a[CC-1];
                if (MsbSet64(a[CC-1])) {
                    if (!MsbSet64(lastB)) break;
                    if (ReverseOrderedLess(a, lb)) break;
                } else if (!MsbSet64(lastB) && ReverseOrderedLess(a, lb)) break;

                laLen = LastNonZero(a);
                if (laLen == 0) break;
                if (laLen < 2) continue;

                int tinyA = 2 * laLen - 2;
                uint64_t lastQA = a[laLen-1];
                if (lastQA >> 32 == 0) {
                    tinyA--;
                    lastQA = (a[laLen-2] >> 32) + (lastQA << 32);
                }

                int gap = tinyA - tinyB;
                uint64_t qDiv = lastQA / lastQB;

                lc = lb;

                if (tinyA >= tinyB) {
                    if (qDiv >> 32 != 0) qDiv = 0xFFFFFFFF;
                    EncSecond(lc, 32 * gap);
                    ld[0] = qDiv;
                    std::fill(ld.begin()+1, ld.end(), 0ULL);
                    EncFirst(lc, ld);
                } else {
                    gap = 0;
                    qDiv = 1;
                }

                while (true) {
                    if (!MsbSet64(lastA)) {
                        if (MsbSet64(lc[CC-1])) break;
                    } else if (!MsbSet64(lc[CC-1])) {
                        // local subtraction
                        ld = lb;
                        EncSecond(ld, 32 * gap);
                        SubContainers(lc, ld);
                        qDiv--;
                        continue;
                    }
                    if (!ReverseOrderedLess(a, lc)) break;
                    // local subtraction
                    ld = lb;
                    EncSecond(ld, 32 * gap);
                    SubContainers(lc, ld);
                    qDiv--;
                }

                ConClear(ld);
                le[0] = qDiv;
                std::fill(le.begin()+1, le.end(), 0ULL);
                AddContainers(ld, le);
                EncSecond(ld, 32 * gap);
                lastB = lb[CC-1];
                AddContainers(result, ld);
                ld = lc;
                SubContainers(a, ld);
            }
        }
        // ESCAPE
        {
            laLen = LastNonZero(a);
            lbLen = LastNonZero(lb);
            while (true) {
                if ((lbLen > 0 && laLen == 0) || a == lb) {
                    ConSet(le, a[0] / lb[0]);
                    AddContainers(result, le);
                    break;
                }
                if ((MsbSet64(lastB) && MsbSet64(lastA)) || !MsbSet64(lastA)) {
                    if (!ReverseOrderedLess(lb, a)) break;
                    ConSet(le, a[0] / lb[0]);
                    AddContainers(result, le);
                }
                break;
            }
        }
        a = result;
        return;
    }
order66:
    ConClear(a);
}

// SetOfEncryptionMethods
inline void SetOfEnc(Con& a, const Con& b, Con& tmp) {
    tmp = a;
    Limeghetti(tmp, b);
    EncFirst(tmp, b);
    SubContainers(a, tmp);
}

// Limegator: modular exponentiation
inline void Limegator(Con& a, const Con& bIn, const Con& cIn) {
    Con result; ConSet(result, 1ULL);
    Con lb; lb = bIn;
    Con la, lc;

    while (true) {
        ConClear(la);
        int lbLen = LastNonZero(lb);
        (void)LastNonZero(la);   // la was just cleared; needed only for the comparison below
        if (lbLen == 0 || ReverseOrderedLess(lb, la)) break;

        if (((uint8_t)lb[0] & 1) != 0) {
            la = result;
            EncFirst(la, a);
            SetOfEnc(la, cIn, lc);
            result = la;
        }
        la = a;
        lc = a;
        EncFirst(la, lc);
        SetOfEnc(la, cIn, lc);
        a = la;

        for (int i = 0; i < CC - 1; i++) {
            lb[i] >>= 1;
            lb[i] |= lb[i+1] << 63;
        }
        lb[CC-1] >>= 1;
    }
    a = result;
}

// CreateKey
inline void CreateKey(uint64_t seed, Con& out, int len = 0) {
    Con la; ConSet(la, seed);
    Con res; ConSet(res, PK2, 4);
    Con lb;
    SetOfEnc(la, res, lb);
    ConSet(res, PK3, 4);
    ConSet(lb, PK1, 4);
    Limegator(res, la, lb);
    if (len == 0) len = LastNonZero(res);
    out = res;
    for (int i = len; i < CC; i++) out[i] = 0;
}

// ─── Keccak / Limerousel ──────────────────────────────────────────────
inline void Limerousel(uint64_t* state) {
    // state has CHECKSUM_CC = 25 elements
    uint64_t lc[5];
    for (int x = 0; x < 24; x++) {
        // theta
        for (int i = 0; i < 5; i++) {
            lc[i] = 0;
            for (int y = 0; y < 5; y++)
                lc[i] ^= state[y * 5 + i];
        }
        for (int i = 0; i < 5; i++) {
            uint64_t left = RotL64(lc[(i+1) % 5], 1);
            uint64_t right = lc[(i + 4) % 5];
            for (int y = 0; y < 5; y++)
                state[y * 5 + i] ^= left ^ right;
        }
        // rho + pi
        uint64_t item = state[1];
        for (int i = 0; i < 24; i++) {
            uint64_t rot = RotL64(item, KECCAK_ROT[i]);
            item = state[KECCAK_POS[i]];
            state[KECCAK_POS[i]] = rot;
        }
        // chi
        for (int i = 0; i < 5; i++) {
            uint64_t a = state[i*5+0], b = state[i*5+1], c = state[i*5+2];
            uint64_t d = state[i*5+3], e = state[i*5+4];
            state[i*5+0] = a ^ (c & ~b);
            state[i*5+1] = b ^ (d & ~c);
            state[i*5+2] = c ^ (e & ~d);
            state[i*5+3] = d ^ (a & ~e);
            state[i*5+4] = e ^ (b & ~a);
        }
        // iota
        state[0] ^= KECCAK_RC[x];
    }
}

inline void CalcSegmentChecksum(uint64_t* ca, const uint64_t* cb, int cbLen) {
    // ca has CHECKSUM_CC elements, cb has cbLen elements
    int laps = ((cbLen * 8) - 137) / 136 + 1;
    for (int i = 0; i < laps; i++) {
        for (int y = 0; y < 17; y++)
            ca[y] ^= cb[i * 17 + y];
        Limerousel(ca);
    }
    ca[0] ^= cb[cbLen - 2];
    ca[1] ^= cb[cbLen - 1];
    ca[2] ^= 6;
    ca[16] ^= 0x8000000000000000ULL;
    Limerousel(ca);
}

// ─── AES-128 (software, ECB encrypt one block) ───────────────────────
inline uint32_t SubWord(uint32_t w) {
    return (uint32_t)SBOX[w & 0xFF]
         | ((uint32_t)SBOX[(w >> 8) & 0xFF] << 8)
         | ((uint32_t)SBOX[(w >> 16) & 0xFF] << 16)
         | ((uint32_t)SBOX[(w >> 24) & 0xFF] << 24);
}

inline uint32_t RotWord(uint32_t w) {
    return (w >> 8) | (w << 24);   // words hold byte 0 in the low bits, so [b0 b1 b2 b3] -> [b1 b2 b3 b0]
}

inline uint8_t GfMul2(uint8_t a) {
    return (uint8_t)((a << 1) ^ ((a & 0x80) ? 0x1B : 0));
}

struct AesKey {
    uint32_t rk[44]; // 11 round keys × 4 words
};

inline void AesExpandKey(const uint8_t key[16], AesKey& ek) {
    static const uint8_t rcon[10] = {1,2,4,8,0x10,0x20,0x40,0x80,0x1B,0x36};
    for (int i = 0; i < 4; i++)
        ek.rk[i] = (uint32_t)key[4*i] | ((uint32_t)key[4*i+1]<<8)
                 | ((uint32_t)key[4*i+2]<<16) | ((uint32_t)key[4*i+3]<<24);
    for (int i = 4; i < 44; i++) {
        uint32_t t = ek.rk[i-1];
        if (i % 4 == 0)
            t = SubWord(RotWord(t)) ^ rcon[i/4 - 1];
        ek.rk[i] = ek.rk[i-4] ^ t;
    }
}

inline void AesEncryptBlock(const AesKey& ek, uint8_t block[16]) {
    uint8_t s[16];
    memcpy(s, block, 16);
    // AddRoundKey 0
    for (int i = 0; i < 16; i++)
        s[i] ^= (uint8_t)(ek.rk[i/4] >> (8*(i%4)));
    for (int r = 1; r <= 10; r++) {
        // SubBytes
        uint8_t t[16];
        for (int i = 0; i < 16; i++) t[i] = SBOX[s[i]];
        // ShiftRows
        s[0] = t[0]; s[1] = t[5]; s[2] = t[10]; s[3] = t[15];
        s[4] = t[4]; s[5] = t[9]; s[6] = t[14]; s[7] = t[3];
        s[8] = t[8]; s[9] = t[13]; s[10]= t[2]; s[11]= t[7];
        s[12]= t[12];s[13]= t[1]; s[14]= t[6]; s[15]= t[11];
        // MixColumns (skip on last round)
        if (r < 10) {
            for (int c = 0; c < 4; c++) {
                uint8_t a0 = s[4*c], a1 = s[4*c+1], a2 = s[4*c+2], a3 = s[4*c+3];
                uint8_t m0 = GfMul2(a0), m1 = GfMul2(a1), m2 = GfMul2(a2), m3 = GfMul2(a3);
                s[4*c+0] = m0 ^ m1 ^ a1 ^ a2 ^ a3;
                s[4*c+1] = a0 ^ m1 ^ m2 ^ a2 ^ a3;
                s[4*c+2] = a0 ^ a1 ^ m2 ^ m3 ^ a3;
                s[4*c+3] = m0 ^ a0 ^ a1 ^ a2 ^ m3;
            }
        }
        // AddRoundKey
        for (int i = 0; i < 16; i++)
            s[i] ^= (uint8_t)(ek.rk[r*4 + i/4] >> (8*(i%4)));
    }
    memcpy(block, s, 16);
}

// AES-OFB decrypt: same key stream for encrypt and decrypt
inline void AesOfbDeencrypt(uint8_t* data, int dataLen, const uint8_t key[16], uint8_t iv[16]) {
    AesKey ek;
    AesExpandKey(key, ek);
    uint8_t state[16];
    memcpy(state, iv, 16);
    for (int off = 0; off < dataLen; off += 16) {
        AesEncryptBlock(ek, state);
        int chunk = std::min(16, dataLen - off);
        for (int j = 0; j < chunk; j++)
            data[off + j] ^= state[j];
    }
}

// ─── HashPublicKeys ───────────────────────────────────────────────────
struct KeyBank {
    uint64_t header[BANK_N];   // 8 uint64
    uint64_t fragment[BANK_N]; // 8 uint64
};

inline void HashPublicKeys(uint64_t* outKey, const Con& cKey1,
                           const Con& cUserId, const KeyBank* banks, int nBanks) {
    Con la, lb;
    for (int i = 0; i < nBanks; i++) {
        ConSet(la, banks[i].header, BANK_N);
        Limegator(la, cUserId, cKey1);
        ConSet(lb, banks[i].fragment, BANK_N);
        Limeghetti(lb, la);
        outKey[i] = lb[0];
    }
}

// ─── DSSS/Lime file format ────────────────────────────────────────────
#pragma pack(push, 1)
struct DsssHeader {
    uint32_t magic;      // "DSSS" = 0x53535344 (little-endian)
    uint32_t unknown1;
    uint32_t encType;    // 0x10 = Lime
    uint32_t unknown2;
};

struct RawSegment {
    uint8_t  keyBanks[KEY_BANKS * sizeof(KeyBank)]; // 4 × 128 = 512
    uint8_t  data[SEG_DATA];                         // 4096
    uint64_t checksum[4];                            // 32
};
static_assert(sizeof(RawSegment) == 0x1220, "segment size mismatch");

struct DsssFooter {
    uint8_t  salt[0x80];
    int64_t  decryptedLen;
    uint32_t signature;
};
#pragma pack(pop)

// ─── top-level decrypt ────────────────────────────────────────────────
// Returns decrypted bytes, or empty vector on failure.
// steamAccountId is the 32-bit Steam Account ID (SteamID64 & 0xFFFFFFFF).
inline std::vector<uint8_t> Decrypt(const std::vector<uint8_t>& raw,
                                     uint32_t steamAccountId) {
    // Validate minimum size
    if (raw.size() < sizeof(DsssHeader) + sizeof(RawSegment) + sizeof(DsssFooter))
        return {};

    // Parse header
    DsssHeader hdr;
    memcpy(&hdr, raw.data(), sizeof(hdr));
    if (hdr.magic != 0x53535344 || hdr.encType != 0x10)
        return {};

    // Calculate segment count
    size_t bodySize = raw.size() - sizeof(DsssHeader) - sizeof(DsssFooter);
    if (bodySize % sizeof(RawSegment) != 0)
        return {};
    int nSegs = (int)(bodySize / sizeof(RawSegment));
    if (nSegs < 1) return {};

    // Parse footer
    DsssFooter ftr;
    memcpy(&ftr, raw.data() + sizeof(DsssHeader) + bodySize, sizeof(ftr));

    // Build containers for key and userId
    uint64_t userId = (uint64_t)steamAccountId;
    Con cKey1; ConSet(cKey1, PK1, 4);
    Con cUserId; ConSet(cUserId, ~userId);

    // Process each segment
    std::vector<uint8_t> output;
    output.reserve(nSegs * SEG_DATA);

    for (int s = 0; s < nSegs; s++) {
        // Read segment
        const uint8_t* segPtr = raw.data() + sizeof(DsssHeader) + s * sizeof(RawSegment);
        RawSegment seg;
        memcpy(&seg, segPtr, sizeof(seg));

        // Parse key banks
        KeyBank banks[KEY_BANKS];
        memcpy(banks, seg.keyBanks, sizeof(banks));

        // Hash public keys → 32-byte AES key (4 uint64)
        uint64_t hashResult[CC];
        memset(hashResult, 0, sizeof(hashResult));
        HashPublicKeys(hashResult, cKey1, cUserId, banks, KEY_BANKS);

        // Extract AES key (first 16 bytes) and IV (next 16 bytes)
        uint8_t aesKey[16], aesIv[16];
        memcpy(aesKey, hashResult, 16);
        memcpy(aesIv, (uint8_t*)hashResult + 16, 16);

        // Decrypt segment data
        AesOfbDeencrypt(seg.data, SEG_DATA, aesKey, aesIv);

        // Validate checksum on first segment
        if (s == 0) {
            uint64_t checksumCon[CHECKSUM_CC];
            memset(checksumCon, 0, sizeof(checksumCon));
            int dataUlongs = SEG_DATA / 8;
            CalcSegmentChecksum(checksumCon, (const uint64_t*)seg.data, dataUlongs);
            bool ok = true;
            for (int i = 0; i < 4; i++) {
                if (checksumCon[i] != seg.checksum[i]) { ok = false; break; }
            }
            if (!ok) return {};
        }

        output.insert(output.end(), seg.data, seg.data + SEG_DATA);
    }

    // Trim to actual decrypted length
    if (ftr.decryptedLen > 0 && (size_t)ftr.decryptedLen < output.size())
        output.resize((size_t)ftr.decryptedLen);

    return output;
}

// Try to extract Steam Account ID from a Steam64 ID
inline uint32_t Steam64ToAccountId(uint64_t steam64) {
    return (uint32_t)(steam64 & 0xFFFFFFFF);
}

} // namespace lime
