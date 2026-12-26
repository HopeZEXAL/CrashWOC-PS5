/* Packs the title folder into an installable .nsp with the header_key and key_area_key_application_00 of a prod.keys file.
 * Nothing leaves the computer. pack [title folder [prod.keys [out.nsp]]] */
#define __USE_MINGW_ANSI_STDIO 1
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sig_key.h" /* a throwaway RSA key: nw_sig_n, nw_sig_d (switch/packer/make_key.py) */

typedef uint8_t u8;
typedef uint32_t u32;
typedef uint64_t u64;

#ifdef _WIN32
#define NW_HOME "USERPROFILE"
#else
#define NW_HOME "HOME"
#endif

static void finish(int code)
{
#ifdef _WIN32
    printf("\nPress Enter to close.\n");
    getchar();
#endif
    exit(code);
}

static void die(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    printf("\nERROR: ");
    vprintf(fmt, ap);
    printf("\n");
    va_end(ap);
    finish(1);
}

static void *alloc(size_t n)
{
    void *p = calloc(1, n ? n : 1);
    if (!p) {
        die("out of memory");
    }
    return p;
}

static void put(u8 *p, u64 v, int n)
{
    for (int i = 0; i < n; i++) {
        p[i] = (u8)(v >> (8 * i));
    }
}

static u64 up(u64 v, u64 to)
{
    return (v + to - 1) / to * to;
}

/* ---- SHA-256 */
static u32 ror(u32 v, int n)
{
    return v >> n | v << (32 - n);
}

static const u32 K[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01,
    0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc,
    0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147,
    0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08,
    0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208,
    0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2
};

static void sha_block(u32 h[8], const u8 *p)
{
    u32 w[64], s[8];
    for (int i = 0; i < 16; i++) {
        w[i] = (u32)p[i * 4] << 24 | (u32)p[i * 4 + 1] << 16 | (u32)p[i * 4 + 2] << 8 | p[i * 4 + 3];
    }
    for (int i = 16; i < 64; i++) {
        u32 a = w[i - 15], b = w[i - 2];
        w[i] = w[i - 16] + (ror(a, 7) ^ ror(a, 18) ^ a >> 3) + w[i - 7] + (ror(b, 17) ^ ror(b, 19) ^ b >> 10);
    }
    memcpy(s, h, sizeof(s));
    for (int i = 0; i < 64; i++) {
        u32 t1 = s[7] + (ror(s[4], 6) ^ ror(s[4], 11) ^ ror(s[4], 25)) + ((s[4] & s[5]) ^ (~s[4] & s[6])) + K[i] + w[i];
        u32 t2 = (ror(s[0], 2) ^ ror(s[0], 13) ^ ror(s[0], 22)) + ((s[0] & s[1]) ^ (s[0] & s[2]) ^ (s[1] & s[2]));
        memmove(s + 1, s, 7 * sizeof(*s));
        s[4] += t1;
        s[0] = t1 + t2;
    }
    for (int i = 0; i < 8; i++) {
        h[i] += s[i];
    }
}

static void sha256(const void *data, u64 n, u8 out[32])
{
    u32 h[8] = { 0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19 };
    const u8 *p = data;
    u8 tail[128] = { 0 };
    u64 whole = n / 64 * 64, rest = n - whole, t = rest < 56 ? 64 : 128;
    for (u64 i = 0; i < whole; i += 64) {
        sha_block(h, p + i);
    }
    memcpy(tail, p + whole, rest);
    tail[rest] = 0x80;
    for (int i = 0; i < 8; i++) {
        tail[t - 1 - i] = (u8)(n * 8 >> (8 * i));
    }
    for (u64 i = 0; i < t; i += 64) {
        sha_block(h, tail + i);
    }
    for (int i = 0; i < 32; i++) {
        out[i] = (u8)(h[i / 4] >> (24 - 8 * (i % 4)));
    }
}

/* ---- AES-128, encryption only */
static u8 sbox[256];

static u8 xt(u8 v)
{
    return (u8)(v << 1 ^ (v >> 7) * 0x1b);
}

static void aes_setup(void)
{
    u8 p = 1, q = 1;
    do {
        p = (u8)(p ^ p << 1 ^ (p >> 7) * 0x1b);
        q ^= q << 1;
        q ^= q << 2;
        q ^= q << 4;
        q ^= (q >> 7) * 0x09;
        u8 x = (u8)(q ^ (q << 1 | q >> 7) ^ (q << 2 | q >> 6) ^ (q << 3 | q >> 5) ^ (q << 4 | q >> 4));
        sbox[p] = x ^ 0x63;
    } while (p != 1);
    sbox[0] = 0x63;
}

typedef struct Aes {
    u8 k[176];
} Aes;

static void aes_key(Aes *a, const u8 key[16])
{
    memcpy(a->k, key, 16);
    u8 rc = 1;
    for (int i = 16; i < 176; i += 4) {
        u8 t[4];
        memcpy(t, a->k + i - 4, 4);
        if (i % 16 == 0) {
            u8 f = t[0];
            t[0] = sbox[t[1]] ^ rc;
            t[1] = sbox[t[2]];
            t[2] = sbox[t[3]];
            t[3] = sbox[f];
            rc = xt(rc);
        }
        for (int j = 0; j < 4; j++) {
            a->k[i + j] = a->k[i - 16 + j] ^ t[j];
        }
    }
}

static void aes_enc(const Aes *a, u8 s[16])
{
    for (int i = 0; i < 16; i++) {
        s[i] ^= a->k[i];
    }
    for (int r = 1; r <= 10; r++) {
        u8 t[16];
        for (int i = 0; i < 16; i++) {
            t[i] = sbox[s[(i + 4 * (i % 4)) % 16]];
        }
        for (int c = 0; c < 16; c += 4) {
            u8 *v = t + c, all = v[0] ^ v[1] ^ v[2] ^ v[3], first = v[0];
            for (int i = 0; i < 4 && r < 10; i++) {
                v[i] ^= all ^ xt(v[i] ^ (i < 3 ? v[i + 1] : first));
            }
        }
        for (int i = 0; i < 16; i++) {
            s[i] = t[i] ^ a->k[r * 16 + i];
        }
    }
}

static void aes_ctr(const u8 key[16], u8 *p, u64 at, u64 n)
{
    Aes a;
    aes_key(&a, key);
    for (u64 i = 0; i < n; i += 16) {
        u8 c[16] = { 0 };
        for (int j = 0; j < 8; j++) {
            c[15 - j] = (u8)((at + i) / 16 >> (8 * j));
        }
        aes_enc(&a, c);
        for (int j = 0; j < 16; j++) {
            p[i + j] ^= c[j];
        }
    }
}

/* Nintendo's XTS: the sector number is big endian. */
static void aes_xts(const u8 key[32], u8 *p, int sectors)
{
    Aes data, tweak;
    aes_key(&data, key);
    aes_key(&tweak, key + 16);
    for (int s = 0; s < sectors; s++) {
        u8 t[16] = { 0 };
        t[15] = (u8)s;
        aes_enc(&tweak, t);
        for (int i = 0; i < 0x200; i += 16) {
            u8 *b = p + s * 0x200 + i;
            for (int j = 0; j < 16; j++) {
                b[j] ^= t[j];
            }
            aes_enc(&data, b);
            for (int j = 0; j < 16; j++) {
                b[j] ^= t[j];
            }
            u8 carry = 0;
            for (int j = 0; j < 16; j++) {
                u8 next = t[j] >> 7;
                t[j] = (u8)(t[j] << 1 | carry);
                carry = next;
            }
            t[0] ^= carry * 0x87;
        }
    }
}

/* ---- RSA-2048 PSS, SHA-256, 32 byte salt */
static void mulmod(u32 r[64], const u32 a[64], const u32 b[64], const u32 n[64])
{
    u32 t[65] = { 0 };
    for (int i = 2047; i >= 0; i--) {
        u32 c = 0;
        for (int j = 0; j < 65; j++) {
            u32 v = t[j];
            t[j] = v << 1 | c;
            c = v >> 31;
        }
        if (a[i / 32] >> (i % 32) & 1) {
            u64 s = 0;
            for (int j = 0; j < 65; j++) {
                s += (u64)t[j] + (j < 64 ? b[j] : 0);
                t[j] = (u32)s;
                s >>= 32;
            }
        }
        for (int k = 0; k < 2; k++) {
            int ge = t[64] != 0, j = 63;
            while (!ge && j >= 0 && t[j] == n[j]) {
                j--;
            }
            if (!ge && j >= 0 && t[j] < n[j]) {
                break;
            }
            int64_t s = 0;
            for (j = 0; j < 65; j++) {
                s += (int64_t)t[j] - (j < 64 ? n[j] : 0);
                t[j] = (u32)s;
                s >>= 32;
            }
        }
    }
    memcpy(r, t, 256);
}

static void to_words(u32 w[64], const u8 b[256])
{
    for (int i = 0; i < 64; i++) {
        const u8 *p = b + 252 - i * 4;
        w[i] = (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3];
    }
}

static void rsa_sign(const u8 *data, u64 size, u8 sig[256])
{
    u8 m[8 + 32 + 32] = { 0 }, em[256] = { 0 }, h[32], block[36];
    sha256(data, size, m + 8);
    sha256(m, 40, m + 40); /* the salt: any value does */
    sha256(m, sizeof(m), h);
    em[190] = 1;
    memcpy(em + 191, m + 40, 32);
    memcpy(em + 223, h, 32);
    em[255] = 0xbc;
    memcpy(block, h, 32);
    for (int i = 0; i < 223; i += 32) {
        u8 mask[32];
        memset(block + 32, 0, 4);
        block[35] = (u8)(i / 32);
        sha256(block, 36, mask);
        for (int j = 0; j < 32 && i + j < 223; j++) {
            em[i + j] ^= mask[j];
        }
    }
    em[0] &= 0x7f;
    u32 n[64], d[64], base[64], r[64] = { 1 };
    to_words(n, nw_sig_n);
    to_words(d, nw_sig_d);
    to_words(base, em);
    for (int i = 2047; i >= 0; i--) {
        mulmod(r, r, r, n);
        if (d[i / 32] >> (i % 32) & 1) {
            mulmod(r, r, base, n);
        }
    }
    for (int i = 0; i < 64; i++) {
        for (int j = 0; j < 4; j++) {
            sig[255 - i * 4 - j] = (u8)(r[i] >> (8 * j));
        }
    }
}

/* ---- files */
typedef struct Blob {
    char name[64];
    u8 *data;
    u64 size;
} Blob;

static Blob load(const char *dir, const char *file, const char *name)
{
    char path[1024];
    Blob b = { "", NULL, 0 };
    snprintf(path, sizeof(path), "%s/%s", dir, file);
    snprintf(b.name, sizeof(b.name), "%s", name);
    FILE *f = fopen(path, "rb");
    if (!f) {
        die("%s is missing. Keep the title folder next to this program.", path);
    }
    fseek(f, 0, SEEK_END);
    b.size = (u64)ftell(f);
    rewind(f);
    b.data = alloc(b.size);
    if (fread(b.data, 1, b.size, f) != b.size) {
        die("cannot read %s", path);
    }
    fclose(f);
    return b;
}

static Blob pfs0(const Blob *files, int n)
{
    u64 names = 0, head = 16 + 24 * (u64)n, size = 0;
    for (int i = 0; i < n; i++) {
        names += strlen(files[i].name) + 1;
        size += files[i].size;
    }
    names = up(head + names, 0x20) - head;
    Blob b = { "", alloc(head + names + size), head + names + size };
    memcpy(b.data, "PFS0", 4);
    put(b.data + 4, (u64)n, 4);
    put(b.data + 8, names, 4);
    u64 at = 0, name = 0;
    for (int i = 0; i < n; i++) {
        u8 *e = b.data + 16 + 24 * i;
        put(e, at, 8);
        put(e + 8, files[i].size, 8);
        put(e + 16, name, 4);
        strcpy((char *)b.data + head + name, files[i].name);
        memcpy(b.data + head + names + at, files[i].data, files[i].size);
        at += files[i].size;
        name += strlen(files[i].name) + 1;
    }
    return b;
}

static u32 romfs_hash(const char *name)
{
    u32 h = 123456789; /* the root's hash, 0, is the parent's part */
    for (; *name; name++) {
        h = (h >> 5 | h << 27) ^ (u8)*name;
    }
    return h;
}

/* Files in the root only. */
static Blob romfs(const Blob *files, int n)
{
    u32 buckets = 3, off[8], next[8], bucket[3] = { ~0u, ~0u, ~0u };
    u64 meta = 0, size = 0, data = 0x200, at[8];
    for (int i = 0; i < n; i++) {
        off[i] = (u32)meta;
        meta += 0x20 + up(strlen(files[i].name), 4);
        size = up(size, 16);
        at[i] = size;
        size += files[i].size;
    }
    u64 tables = up(data + size, 16), total = tables + 4 + 0x18 + buckets * 4 + meta;
    Blob b = { "", alloc(total), total };
    u64 h[10] = { 0x50, tables, 4, tables + 4, 0x18, tables + 0x1c, buckets * 4, tables + 0x1c + buckets * 4, meta, data };
    for (int i = 0; i < 10; i++) {
        put(b.data + i * 8, h[i], 8);
    }
    u8 *dir = b.data + tables + 4;
    put(dir + 4, ~0u, 4);  /* sibling */
    put(dir + 8, ~0u, 4);  /* child */
    put(dir + 16, ~0u, 4); /* next in the bucket */
    for (int i = 0; i < n; i++) {
        u8 *e = b.data + h[7] + off[i];
        u32 k = romfs_hash(files[i].name) % buckets;
        next[i] = bucket[k];
        bucket[k] = off[i];
        put(e + 4, i + 1 < n ? off[i + 1] : ~0u, 4);
        put(e + 8, at[i], 8);
        put(e + 16, files[i].size, 8);
        put(e + 24, next[i], 4);
        put(e + 28, strlen(files[i].name), 4);
        memcpy(e + 32, files[i].name, strlen(files[i].name));
        memcpy(b.data + data + at[i], files[i].data, files[i].size);
    }
    for (u32 i = 0; i < buckets; i++) {
        put(b.data + h[5] + i * 4, bucket[i], 4);
    }
    return b;
}

/* A hash per block; full: the last block is hashed with its padding. */
static Blob hashes(const Blob *in, u64 block, int full)
{
    u64 n = up(in->size, block) / block;
    Blob b = { "", alloc(up(n * 32, block)), n * 32 };
    for (u64 i = 0; i < n; i++) {
        u64 left = in->size - i * block, take = left < block ? left : block;
        u8 *pad = alloc(block);
        memcpy(pad, in->data + i * block, take);
        sha256(pad, full ? block : take, b.data + i * 32);
        free(pad);
    }
    return b;
}

enum { PROGRAM, META, CONTROL };

static u8 header_key[32], area_key[16];
static const u8 content_key[16] = "NuWorld-Switch!"; /* sealed in the key area, as every title's */

/* One section: a PFS0 (hashed per 4 KB) or a RomFS (IVFC). Its name comes out as its id. */
static Blob nca(int type, u64 title, Blob body)
{
    u8 head[0xc00] = { 0 }, *fs = head + 0x400;
    Blob sec = { "", NULL, 0 };
    if (type == CONTROL) {
        const u64 block = 0x4000;
        Blob lv[6];
        lv[5] = body;
        for (int i = 4; i >= 0; i--) {
            lv[i] = hashes(&lv[i + 1], block, 1);
        }
        for (int i = 0; i < 6; i++) {
            sec.size += up(lv[i].size, block);
        }
        sec.data = alloc(sec.size);
        fs[2] = 0;
        fs[3] = 3;
        memcpy(fs + 8, "IVFC", 4);
        put(fs + 12, 0x20000, 4);
        put(fs + 16, 0x20, 4);
        put(fs + 20, 7, 4);
        u64 at = 0;
        for (int i = 0; i < 6; i++) {
            put(fs + 24 + i * 24, at, 8);
            put(fs + 32 + i * 24, lv[i].size, 8);
            put(fs + 40 + i * 24, 14, 4);
            memcpy(sec.data + at, lv[i].data, lv[i].size);
            at += up(lv[i].size, block);
        }
        sha256(sec.data, block, fs + 8 + 0xc0);
    } else {
        Blob h = hashes(&body, 0x1000, 0);
        u64 start = up(h.size, 0x200);
        sec.size = up(start + body.size, 0x200);
        sec.data = alloc(sec.size);
        memcpy(sec.data, h.data, h.size);
        memcpy(sec.data + start, body.data, body.size);
        fs[2] = 1;
        fs[3] = 2;
        sha256(h.data, h.size, fs + 8);
        put(fs + 40, 0x1000, 4);
        put(fs + 44, 2, 4);
        put(fs + 48, 0, 8);
        put(fs + 56, h.size, 8);
        put(fs + 64, start, 8);
        put(fs + 72, body.size, 8);
    }
    fs[0] = 2;
    fs[4] = 3; /* AES-CTR */
    Blob out = { "", alloc(0xc00 + sec.size), 0xc00 + sec.size };
    memcpy(out.data + 0xc00, sec.data, sec.size);
    aes_ctr(content_key, out.data + 0xc00, 0xc00, sec.size);

    memcpy(head + 0x200, "NCA3", 4);
    head[0x205] = (u8)type;
    put(head + 0x208, out.size, 8);
    put(head + 0x210, title, 8);
    put(head + 0x21c, 0x000c1100, 4);
    put(head + 0x240, 0xc00 / 0x200, 4);
    put(head + 0x244, out.size / 0x200, 4);
    head[0x248] = 1;
    sha256(fs, 0x200, head + 0x280);
    Aes a;
    aes_key(&a, area_key);
    memcpy(head + 0x320, content_key, 16);
    for (int i = 0; i < 4; i++) {
        aes_enc(&a, head + 0x300 + i * 16);
    }
    rsa_sign(head + 0x200, 0x200, head + 0x100); /* checked against the key in the program's npdm */
    aes_xts(header_key, head, 6);
    memcpy(out.data, head, sizeof(head));
    return out;
}

static void hex(char *out, const u8 *p, int n)
{
    for (int i = 0; i < n; i++) {
        sprintf(out + i * 2, "%02x", p[i]);
    }
}

static int read_keys(const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f) {
        return 0;
    }
    printf("Keys: %s\n", path);
    char line[1024], name[128], value[600];
    int found = 0;
    while (fgets(line, sizeof(line), f)) {
        if (sscanf(line, " %127[A-Za-z0-9_] = %599[0-9A-Fa-f]", name, value) != 2) {
            continue;
        }
        u8 *to = strcmp(name, "header_key") == 0 ? header_key : strcmp(name, "key_area_key_application_00") == 0 ? area_key : NULL;
        size_t n = to == header_key ? 32 : 16;
        if (to && strlen(value) == n * 2) {
            for (size_t i = 0; i < n; i++) {
                unsigned v;
                sscanf(value + i * 2, "%2x", &v);
                to[i] = (u8)v;
            }
            found |= to == header_key ? 1 : 2;
        }
    }
    fclose(f);
    if (found != 3) {
        die("that file lacks %s", found & 1 ? "key_area_key_application_00" : "header_key");
    }
    return 1;
}

int main(int argc, char **argv)
{
    const char *dir = argc > 1 ? argv[1] : "title", *out = argc > 3 ? argv[3] : "CrashWOC-Switch.nsp";
    char path[1024];
    aes_setup();
    printf("CrashWOC-Switch packer\n\n");
    const char *home = getenv(NW_HOME);
    snprintf(path, sizeof(path), "%s/.switch/prod.keys", home ? home : ".");
    if (argc > 2 ? !read_keys(argv[2]) : !read_keys("prod.keys") && !read_keys(path)) {
        die("no prod.keys found. Dump the keys of your own Switch (Lockpick_RCM) and put prod.keys next to this program.");
    }
    Blob exe[2] = { load(dir, "main", "main"), load(dir, "main.npdm", "main.npdm") };
    Blob info[2] = { load(dir, "control.nacp", "control.nacp"), load(dir, "icon.jpg", "icon_AmericanEnglish.dat") };

    u8 *npdm = exe[1].data;
    u32 aci = npdm[0x70] | npdm[0x71] << 8 | npdm[0x72] << 16, acid = npdm[0x78] | npdm[0x79] << 8 | npdm[0x7a] << 16;
    if (exe[1].size < 0x80 || memcmp(npdm, "META", 4) != 0 || acid + 0x204 > exe[1].size ||
        memcmp(npdm + acid + 0x200, "ACID", 4) != 0) {
        die("main.npdm is damaged");
    }
    memcpy(npdm + acid + 0x100, nw_sig_n, 256);
    u64 title = 0;
    for (int i = 7; i >= 0; i--) {
        title = title << 8 | npdm[aci + 0x10 + i];
    }
    Blob files[3] = { nca(PROGRAM, title, pfs0(exe, 2)), nca(CONTROL, title, romfs(info, 2)) };

    u8 meta[0x20 + 0x10 + 2 * 0x38 + 0x20] = { 0 };
    put(meta, title, 8);
    meta[0x0c] = 0x80; /* an application */
    put(meta + 0x0e, 0x10, 2);
    put(meta + 0x10, 2, 2);
    put(meta + 0x20, title + 0x1000, 8);
    for (int i = 0; i < 2; i++) {
        u8 *r = meta + 0x30 + i * 0x38;
        sha256(files[i].data, files[i].size, r);
        memcpy(r + 0x20, r, 16);
        put(r + 0x30, files[i].size, 6);
        r[0x36] = i ? 3 : 1;
        hex(files[i].name, r, 16);
        strcat(files[i].name, ".nca");
    }
    Blob cnmt = { "", meta, sizeof(meta) };
    snprintf(cnmt.name, sizeof(cnmt.name), "Application_%016llx.cnmt", (unsigned long long)title);
    files[2] = nca(META, title, pfs0(&cnmt, 1));
    u8 id[32];
    sha256(files[2].data, files[2].size, id);
    hex(files[2].name, id, 16);
    strcat(files[2].name, ".cnmt.nca");

    Blob nsp = pfs0(files, 3);
    FILE *f = fopen(out, "wb");
    if (!f || fwrite(nsp.data, 1, nsp.size, f) != nsp.size || fclose(f) != 0) {
        die("cannot write %s", out);
    }
    printf("\nDone: %s (%llu MB, title %016llx)\n", out, (unsigned long long)(nsp.size >> 20), (unsigned long long)title);
    finish(0);
}
