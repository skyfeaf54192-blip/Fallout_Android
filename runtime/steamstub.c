/* SteamStub Variant 2.1 (x86) unpacker for TESV.exe (Skyrim, 2011) and
 * FalloutNV.exe (Fallout: New Vegas 1.4.0.525 / 525a, Steam).
 *
 * The retail Steam TESV.exe ships SteamStub-encrypted: its real .text is
 * AES-256-CBC encrypted and a .bind section holds the DRM stub + payload.
 * This decrypts .text in memory at load time so the port runs directly off
 * the user's own stock exe, with no Steamless/unpacked copy needed.
 *
 * It mirrors Steamless' Variant21 unpacker (atom0s, CC BY-NC-ND) but avoids
 * the full stub disassembly and SteamDRMP.dll XTEA decode: the DRM header is
 * self-located by scanning .bind for the window that SteamXor-decodes to the
 * known SteamAppID, and the AES key/iv/stolen-byte offsets inside the decoded
 * payload are fixed per game (table k_profiles below: one entry per shipped
 * Steam build). The result is verified against that build's known plaintext
 * .text prologue before it is trusted, so a different/unknown exe fails
 * loudly instead of loading garbage.
 *
 * FalloutNV.exe (2026-12-05): same Variant 2.1 header layout (AppID 22380 at
 * field 0x2C, payload 0x1000 bytes) but the SteamDRMP offsets differ from
 * Skyrim's; they were found by decrypting .text and checking the result (block
 * 1 = MSVC int3 padding, block 0 = a push ebp/mov ebp,esp prologue, OEP =
 * call __security_init_cookie / jmp __tmainCRTStartup at 0xECC4DB).
 *
 * No code from the game is embedded here - only the DRM layout constants.
 */
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#include "rt.h"   /* LOG, rt_fatal */

/* One entry per known Steam build: AppID (to find the DRM header), payload
 * offsets (Steamless SteamDrmpOffsets) and the decrypted .text[0..16). */
typedef struct {
    const char *name;
    uint32_t appid;
    uint32_t off_oep;     /* original entry point VA (SteamDrmpOffsets[2]) */
    uint32_t off_aeskey;  /* AES-256 key    (SteamDrmpOffsets[5]) */
    uint32_t off_aesiv;   /* stored AES IV  (SteamDrmpOffsets[6]) */
    uint32_t off_stolen;  /* stolen bytes   (SteamDrmpOffsets[7]) */
    uint8_t prologue[16]; /* known plaintext .text[0..16) */
} steamstub_profile;

static const steamstub_profile k_profiles[] = {
    /* Skyrim (2011) TESV.exe 1.9.32.0.8: ret 4; int3 pad */
    { "TESV.exe", 72850u, 0xD2C, 0xA58, 0xC88, 0xC98,
      {0xc2,0x04,0x00,0xcc,0xcc,0xcc,0xcc,0xcc,0xcc,0xcc,0xcc,0xcc,0xcc,0xcc,0xcc,0xcc} },
    /* Fallout: New Vegas FalloutNV.exe 1.4.0.525 (Steam): push ebp; mov ebp,esp;
     * mov eax,[ebp+8]; push eax; call +0x14; mov ecx,eax; call ... */
    { "FalloutNV.exe", 22380u, 0x254, 0x938, 0x468, 0x478,
      {0x55,0x8b,0xec,0x8b,0x45,0x08,0x50,0xe8,0x14,0x00,0x00,0x00,0x8b,0xc8,0xe8,0x2d} },
    /* Another Steam build (e.g. New Vegas 1.4.0.525a): tools/steamstub_unpack.py
     * finds its offsets and prologue at build time and writes them into gen/. */
#if defined(__has_include)
#if __has_include("steamstub_extra.h")
#include "steamstub_extra.h"
    STEAMSTUB_EXTRA_PROFILE
#endif
#endif
};
#define N_PROFILES ((int)(sizeof(k_profiles) / sizeof(k_profiles[0])))

/* Name of the profile the last successful steamstub_unpack() used, or NULL. */
const char *steamstub_last_game;

/* ---- AES-256 (decrypt only); compact, public-domain style (tiny-AES) ---- */
#define AES_Nb 4
#define AES_Nk 8
#define AES_Nr 14
#define AES_KEYEXP 240  /* 4*Nb*(Nr+1) */

static const uint8_t k_sbox[256] = {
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
 0x8c,0xa1,0x89,0x0d,0xbf,0xe6,0x42,0x68,0x41,0x99,0x2d,0x0f,0xb0,0x54,0xbb,0x16};

static const uint8_t k_rsbox[256] = {
 0x52,0x09,0x6a,0xd5,0x30,0x36,0xa5,0x38,0xbf,0x40,0xa3,0x9e,0x81,0xf3,0xd7,0xfb,
 0x7c,0xe3,0x39,0x82,0x9b,0x2f,0xff,0x87,0x34,0x8e,0x43,0x44,0xc4,0xde,0xe9,0xcb,
 0x54,0x7b,0x94,0x32,0xa6,0xc2,0x23,0x3d,0xee,0x4c,0x95,0x0b,0x42,0xfa,0xc3,0x4e,
 0x08,0x2e,0xa1,0x66,0x28,0xd9,0x24,0xb2,0x76,0x5b,0xa2,0x49,0x6d,0x8b,0xd1,0x25,
 0x72,0xf8,0xf6,0x64,0x86,0x68,0x98,0x16,0xd4,0xa4,0x5c,0xcc,0x5d,0x65,0xb6,0x92,
 0x6c,0x70,0x48,0x50,0xfd,0xed,0xb9,0xda,0x5e,0x15,0x46,0x57,0xa7,0x8d,0x9d,0x84,
 0x90,0xd8,0xab,0x00,0x8c,0xbc,0xd3,0x0a,0xf7,0xe4,0x58,0x05,0xb8,0xb3,0x45,0x06,
 0xd0,0x2c,0x1e,0x8f,0xca,0x3f,0x0f,0x02,0xc1,0xaf,0xbd,0x03,0x01,0x13,0x8a,0x6b,
 0x3a,0x91,0x11,0x41,0x4f,0x67,0xdc,0xea,0x97,0xf2,0xcf,0xce,0xf0,0xb4,0xe6,0x73,
 0x96,0xac,0x74,0x22,0xe7,0xad,0x35,0x85,0xe2,0xf9,0x37,0xe8,0x1c,0x75,0xdf,0x6e,
 0x47,0xf1,0x1a,0x71,0x1d,0x29,0xc5,0x89,0x6f,0xb7,0x62,0x0e,0xaa,0x18,0xbe,0x1b,
 0xfc,0x56,0x3e,0x4b,0xc6,0xd2,0x79,0x20,0x9a,0xdb,0xc0,0xfe,0x78,0xcd,0x5a,0xf4,
 0x1f,0xdd,0xa8,0x33,0x88,0x07,0xc7,0x31,0xb1,0x12,0x10,0x59,0x27,0x80,0xec,0x5f,
 0x60,0x51,0x7f,0xa9,0x19,0xb5,0x4a,0x0d,0x2d,0xe5,0x7a,0x9f,0x93,0xc9,0x9c,0xef,
 0xa0,0xe0,0x3b,0x4d,0xae,0x2a,0xf5,0xb0,0xc8,0xeb,0xbb,0x3c,0x83,0x53,0x99,0x61,
 0x17,0x2b,0x04,0x7e,0xba,0x77,0xd6,0x26,0xe1,0x69,0x14,0x63,0x55,0x21,0x0c,0x7d};

static const uint8_t k_rcon[11] = {0x8d,0x01,0x02,0x04,0x08,0x10,0x20,0x40,0x80,0x1b,0x36};

static void aes_key_expansion(uint8_t *rk, const uint8_t *key) {
    unsigned i, j, k;
    uint8_t t[4];
    for (i = 0; i < AES_Nk; i++) {
        rk[i*4+0] = key[i*4+0]; rk[i*4+1] = key[i*4+1];
        rk[i*4+2] = key[i*4+2]; rk[i*4+3] = key[i*4+3];
    }
    for (i = AES_Nk; i < AES_Nb * (AES_Nr + 1); i++) {
        k = (i - 1) * 4;
        t[0] = rk[k+0]; t[1] = rk[k+1]; t[2] = rk[k+2]; t[3] = rk[k+3];
        if (i % AES_Nk == 0) {
            uint8_t tmp = t[0]; t[0] = t[1]; t[1] = t[2]; t[2] = t[3]; t[3] = tmp;
            t[0] = k_sbox[t[0]]; t[1] = k_sbox[t[1]]; t[2] = k_sbox[t[2]]; t[3] = k_sbox[t[3]];
            t[0] ^= k_rcon[i / AES_Nk];
        } else if (i % AES_Nk == 4) {
            t[0] = k_sbox[t[0]]; t[1] = k_sbox[t[1]]; t[2] = k_sbox[t[2]]; t[3] = k_sbox[t[3]];
        }
        j = i * 4; k = (i - AES_Nk) * 4;
        rk[j+0] = rk[k+0] ^ t[0]; rk[j+1] = rk[k+1] ^ t[1];
        rk[j+2] = rk[k+2] ^ t[2]; rk[j+3] = rk[k+3] ^ t[3];
    }
}

static uint8_t xtime(uint8_t x) { return (uint8_t)((x << 1) ^ (((x >> 7) & 1) * 0x1b)); }
static uint8_t mul(uint8_t x, uint8_t y) {
    return (uint8_t)(((y & 1) * x) ^
        ((y >> 1 & 1) * xtime(x)) ^
        ((y >> 2 & 1) * xtime(xtime(x))) ^
        ((y >> 3 & 1) * xtime(xtime(xtime(x)))) ^
        ((y >> 4 & 1) * xtime(xtime(xtime(xtime(x))))));
}

static void add_round_key(uint8_t round, uint8_t *st, const uint8_t *rk) {
    for (int i = 0; i < 16; i++) st[i] ^= rk[round * AES_Nb * 4 + i];
}
static void inv_sub_bytes(uint8_t *st) { for (int i = 0; i < 16; i++) st[i] = k_rsbox[st[i]]; }
static void inv_shift_rows(uint8_t *s) {
    uint8_t t;
    t = s[13]; s[13] = s[9]; s[9] = s[5]; s[5] = s[1]; s[1] = t;
    t = s[2]; s[2] = s[10]; s[10] = t; t = s[6]; s[6] = s[14]; s[14] = t;
    t = s[3]; s[3] = s[7]; s[7] = s[11]; s[11] = s[15]; s[15] = t;
}
static void inv_mix_columns(uint8_t *s) {
    for (int i = 0; i < 16; i += 4) {
        uint8_t a = s[i], b = s[i+1], c = s[i+2], d = s[i+3];
        s[i+0] = (uint8_t)(mul(a,0x0e) ^ mul(b,0x0b) ^ mul(c,0x0d) ^ mul(d,0x09));
        s[i+1] = (uint8_t)(mul(a,0x09) ^ mul(b,0x0e) ^ mul(c,0x0b) ^ mul(d,0x0d));
        s[i+2] = (uint8_t)(mul(a,0x0d) ^ mul(b,0x09) ^ mul(c,0x0e) ^ mul(d,0x0b));
        s[i+3] = (uint8_t)(mul(a,0x0b) ^ mul(b,0x0d) ^ mul(c,0x09) ^ mul(d,0x0e));
    }
}
static void aes_decrypt_block(const uint8_t *rk, uint8_t *st) {
    add_round_key(AES_Nr, st, rk);
    for (int round = AES_Nr - 1; round > 0; round--) {
        inv_shift_rows(st); inv_sub_bytes(st); add_round_key((uint8_t)round, st, rk); inv_mix_columns(st);
    }
    inv_shift_rows(st); inv_sub_bytes(st); add_round_key(0, st, rk);
}

/* ---- SteamXor: xor-chain decode; key=0 reads first dword as the key ---- */
static uint32_t rd32(const uint8_t *p) { return p[0] | p[1]<<8 | p[2]<<16 | (uint32_t)p[3]<<24; }
static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | p[1]<<8); }

static uint32_t steam_xor(uint8_t *d, uint32_t size, uint32_t key) {
    uint32_t off = 0;
    if (key == 0) { off = 4; key = rd32(d); }
    for (uint32_t x = off; x + 4 <= size; x += 4) {
        uint32_t v = rd32(d + x);
        uint32_t o = v ^ key;
        d[x+0] = (uint8_t)o; d[x+1] = (uint8_t)(o>>8); d[x+2] = (uint8_t)(o>>16); d[x+3] = (uint8_t)(o>>24);
        key = v;
    }
    return key;
}

/* Decrypts the SteamStub-protected main code section of the PE in `buf`
 * (whole file image, `n` bytes) in place. Returns:
 *   1  = decrypted successfully (buf now holds plaintext .text),
 *   0  = not a SteamStub file (no .bind section) - caller loads normally,
 *  -1  = SteamStub but could not decrypt / verify (caller should fail).
 *
 * On success, *oep_out receives the original entry-point VA recovered from the
 * payload. The stub left the PE AddressOfEntryPoint pointing at itself (in
 * .bind), so the caller must enter at this OEP instead. */
int steamstub_unpack(uint8_t *buf, long n, uint32_t *oep_out) {
    if (oep_out) *oep_out = 0;
    steamstub_last_game = NULL;
    if (n < 0x200) return 0;
    uint32_t pe = rd32(buf + 0x3C);
    if (pe + 24 > (uint32_t)n || rd32(buf + pe) != 0x4550) return 0;
    uint16_t nsec = rd16(buf + pe + 6);
    uint16_t optsz = rd16(buf + pe + 20);
    const uint8_t *opt = buf + pe + 24;
    uint32_t image_base = rd32(opt + 28);
    const uint8_t *sectab = opt + optsz;

    /* Locate .bind and the main code section (first section = .text). */
    const uint8_t *bind = NULL, *text = NULL;
    for (int i = 0; i < nsec; i++) {
        const uint8_t *s = sectab + 40 * i;
        if (!memcmp(s, ".bind", 6)) bind = s;
        if (i == 0) text = s;
    }
    if (!bind || !text) return 0;  /* no .bind -> already unpacked */

    uint32_t bind_raw = rd32(bind + 20), bind_rawsz = rd32(bind + 16);
    uint32_t text_raw = rd32(text + 20), text_rawsz = rd32(text + 16), text_vsz = rd32(text + 8);
    if ((long)(bind_raw + bind_rawsz) > n || (long)(text_raw + text_rawsz) > n) return -1;

    /* Step 1: self-locate the DRM header in .bind. Scan 4-byte-aligned windows;
     * the real header is the one that SteamXor-decodes (key=0) to SteamAppID at
     * field 0x2C (normal layout) or 0x28 (0xD0 variant). We only need to decode
     * through PayloadDataVA/Size/AppID, i.e. up to field+4 bytes. */
    uint8_t win[0x40];
    long hdr_base = -1; uint32_t appid_field = 0;
    const steamstub_profile *pr = NULL;
    for (uint32_t base = 0; hdr_base < 0 && base + 0x40 <= bind_rawsz; base += 4) {
        memcpy(win, buf + bind_raw + base, 0x40);
        steam_xor(win, 0x40, 0);
        for (int g = 0; g < N_PROFILES && hdr_base < 0; g++) {
            if (rd32(win + 0x2C) == k_profiles[g].appid) { hdr_base = base; appid_field = 0x2C; pr = &k_profiles[g]; }
            else if (rd32(win + 0x28) == k_profiles[g].appid) { hdr_base = base; appid_field = 0x28; pr = &k_profiles[g]; }
        }
    }
    if (hdr_base < 0) { LOG("steamstub: DRM header (no known appid) not found in .bind"); return -1; }

    /* Decode the header fields we need. PayloadDataVirtualAddress @ af-8 (a VA),
     * PayloadDataSize @ af-4. */
    memcpy(win, buf + bind_raw + hdr_base, 0x40);
    steam_xor(win, 0x40, 0);
    uint32_t pdva = rd32(win + appid_field - 8);
    uint32_t pds  = rd32(win + appid_field - 4);
    LOG("steamstub: %s header (appid %u) at .bind+%#lx appid_field=%#x payloadVA=%#x size=%#x",
        pr->name, pr->appid, (unsigned long)hdr_base, appid_field, pdva, pds);
    if (!pds || pds > 0x100000) return -1;

    /* VA -> file offset via the section table. */
    uint32_t prva = (pdva > image_base) ? pdva - image_base : pdva;
    long payoff = -1;
    for (int i = 0; i < nsec; i++) {
        const uint8_t *s = sectab + 40 * i;
        uint32_t va = rd32(s + 12), vs = rd32(s + 8), rs = rd32(s + 16), rp = rd32(s + 20);
        uint32_t span = vs > rs ? vs : rs;
        if (prva >= va && prva < va + span) { payoff = rp + (prva - va); break; }
    }
    if (payoff < 0 || payoff + pds > n) { LOG("steamstub: payload offset out of range"); return -1; }

    /* Step 2: decode the payload (key=0 -> first dword is its key). */
    uint8_t *payload = (uint8_t *)malloc(pds);
    if (!payload) return -1;
    memcpy(payload, buf + payoff, pds);
    steam_xor(payload, pds, 0);
    /* Several builds share an AppID (New Vegas 1.4.0.525 and 525a): use the
     * last profile for it whose offsets decrypt .text[0..16) to its prologue
     * (the one generated into gen/ for the lifted exe comes last). */
    {
        const steamstub_profile *pick = NULL;
        for (int g = N_PROFILES - 1; g >= 0 && !pick; g--) {
            const steamstub_profile *q = &k_profiles[g];
            if (q->appid != pr->appid) continue;
            if (q->off_stolen + 16 > pds || q->off_aeskey + 32 > pds ||
                q->off_aesiv + 16 > pds || q->off_oep + 4 > pds) continue;
            uint8_t rk0[AES_KEYEXP], iv0[16], b0[16];
            aes_key_expansion(rk0, payload + q->off_aeskey);
            memcpy(iv0, payload + q->off_aesiv, 16);
            aes_decrypt_block(rk0, iv0);
            memcpy(b0, payload + q->off_stolen, 16);
            aes_decrypt_block(rk0, b0);
            for (int i = 0; i < 16; i++) b0[i] ^= iv0[i];
            if (!memcmp(b0, q->prologue, 16)) pick = q;
        }
        if (!pick) {
            free(payload);
            LOG("steamstub: no known %s build decrypts this exe (rebuild gen/ from it)", pr->name);
            return -1;
        }
        pr = pick;
    }

    /* Step 5: AES-256-CBC decrypt the code section.
     * key/iv/stolen sit at fixed offsets in the payload for this build. The
     * stored IV is itself AES-ECB-encrypted with the key (Steamless RebuildIv),
     * so decrypt one block to recover the real CBC IV. The encrypted size is
     * the code section's virtual size, 16-aligned. */
    uint8_t rk[AES_KEYEXP];
    aes_key_expansion(rk, payload + pr->off_aeskey);
    uint8_t iv[16];
    memcpy(iv, payload + pr->off_aesiv, 16);
    aes_decrypt_block(rk, iv);           /* RebuildIv */
    uint8_t stolen[16];
    memcpy(stolen, payload + pr->off_stolen, 16);

    uint32_t encsize = (text_vsz + 15u) & ~0xFu;
    if (encsize > text_rawsz) encsize = text_rawsz & ~0xFu;

    /* Exactly as Steamless: the plaintext is CBC-decrypt(stolen ++ ciphertext)
     * truncated to encsize. The leading "stolen" block holds the 16 bytes the
     * stub carved out of the real .text start, so decrypting it recovers
     * .text[0..16) and every later block follows. prev holds the previous
     * ciphertext block (stolen for block 0, rebuilt IV applied to block 0). */
    uint8_t *ct = buf + text_raw;        /* ciphertext == the on-disk .text */
    uint32_t nblk = encsize / 16;        /* output blocks wanted */
    uint8_t blk[16], prev[16];
    if (nblk == 0) { free(payload); LOG("steamstub: empty code section"); return -1; }

    /* Block 0 comes from the stolen bytes; verify before overwriting anything. */
    memcpy(blk, stolen, 16);
    aes_decrypt_block(rk, blk);
    for (int i = 0; i < 16; i++) blk[i] ^= iv[i];
    if (memcmp(blk, pr->prologue, 16) != 0) {
        free(payload);
        LOG("steamstub: decrypt verification failed (unexpected exe build?)");
        return -1;
    }

    /* We now generate output blocks 1..nblk-1 from ciphertext[0..nblk-2] and
     * then drop block 0 into place. To do it in place without clobbering a
     * ciphertext block before it is consumed, walk high-to-low: output block k
     * = Dec(ciphertext[k-1]) ^ ciphertext[k-2]  (ciphertext[-1] = stolen). */
    for (uint32_t k = nblk - 1; k >= 1; k--) {
        memcpy(blk, ct + (k - 1) * 16, 16);          /* ciphertext[k-1] */
        aes_decrypt_block(rk, blk);
        if (k >= 2) { memcpy(prev, ct + (k - 2) * 16, 16); }
        else        { memcpy(prev, stolen, 16); }     /* ciphertext[-1] */
        for (int i = 0; i < 16; i++) blk[i] ^= prev[i];
        memcpy(ct + k * 16, blk, 16);                 /* real .text[k] */
    }
    /* block 0 = Dec(stolen) ^ iv, computed above */
    memcpy(blk, stolen, 16);
    aes_decrypt_block(rk, blk);
    for (int i = 0; i < 16; i++) blk[i] ^= iv[i];
    memcpy(ct, blk, 16);

    /* Recover the original entry point: the stub left the PE AddressOfEntryPoint
     * pointing at itself in .bind, so the caller must enter here instead. */
    if (oep_out) {
        *oep_out = rd32(payload + pr->off_oep);
        LOG("steamstub: original entry point VA = %#x", *oep_out);
    }

    free(payload);
    steamstub_last_game = pr->name;
    LOG("steamstub: .text decrypted in place (%u bytes)", encsize);
    return 1;
}
