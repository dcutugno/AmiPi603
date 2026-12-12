/* SPDX-License-Identifier: MPL-2.0
 * Original SHA-256 and AP603WF1 reader. Constants and operations follow FIPS 180-4.
 * Digests detect corruption; this format does not authenticate its sender.
 */
#include "firmware_container.h"

static uint32_t rotate(uint32_t x, unsigned n) { return (x >> n) | (x << (32 - n)); }
static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static uint32_t le32(const uint8_t *p) { return (uint32_t)p[3] << 24 | (uint32_t)p[2] << 16 | (uint32_t)p[1] << 8 | p[0]; }
static void block(uint32_t h[8], const uint8_t p[64])
{
    static const uint32_t k[64] = {
        0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
        0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
        0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
        0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
        0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,
        0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
        0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,
        0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2
    };
    uint32_t w[64];
    for (unsigned i = 0; i < 16; i++) w[i] = be32(p + 4*i);
    for (unsigned i = 16; i < 64; i++) {
        uint32_t a = w[i-15], b = w[i-2];
        w[i] = w[i-16] + (rotate(a,7)^rotate(a,18)^(a>>3)) + w[i-7] + (rotate(b,17)^rotate(b,19)^(b>>10));
    }
    uint32_t a=h[0], b=h[1], c=h[2], d=h[3], e=h[4], f=h[5], g=h[6], z=h[7];
    for (unsigned i = 0; i < 64; i++) {
        uint32_t t = z + (rotate(e,6)^rotate(e,11)^rotate(e,25)) + ((e&f)^(~e&g)) + k[i] + w[i];
        uint32_t u = (rotate(a,2)^rotate(a,13)^rotate(a,22)) + ((a&b)^(a&c)^(b&c));
        z=g; g=f; f=e; e=d+t; d=c; c=b; b=a; a=t+u;
    }
    h[0]+=a; h[1]+=b; h[2]+=c; h[3]+=d; h[4]+=e; h[5]+=f; h[6]+=g; h[7]+=z;
}
void wifiFirmwareSHA256(const void *data, size_t size, uint8_t digest[32])
{
    const uint8_t *p = data;
    uint64_t bits = (uint64_t)size * 8;
    uint32_t h[8] = {0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19};
    while (size >= 64) { block(h,p); p+=64; size-=64; }
    uint8_t tail[128] = {0};
    for (size_t i = 0; i < size; i++) tail[i] = p[i];
    tail[size] = 0x80;
    size_t end = size < 56 ? 64 : 128;
    for (unsigned i = 0; i < 8; i++) tail[end-1-i] = (uint8_t)(bits >> (8*i));
    block(h,tail);
    if (end == 128) block(h,tail+64);
    for (unsigned i = 0; i < 32; i++) digest[i] = (uint8_t)(h[i/4] >> (24-8*(i%4)));
}
static int padding(const uint8_t *p, size_t size, size_t *pos)
{
    size_t end = (*pos + 4095) & ~(size_t)4095;
    if (end > size) return 0;
    while (*pos < end) if (p[(*pos)++]) return 0;
    return 1;
}
int wifiFirmwareParse(const void *image, size_t size, struct WiFiFirmwareFiles *out)
{
    static const char names[3][32] = {"cyfmac43455-sdio.bin", "cyfmac43455-sdio.clm_blob", "brcmfmac43455-sdio.txt"};
    const uint8_t *p = image;
    struct WiFiFirmwareFiles result = {{{0,0},{0,0},{0,0}}};
    if (!out) return 0;
    *out = result;
    if (!p || size < WIFI_ROM_SIZE + 16 || size > WIFI_INITRAMFS_MAX) return 0;
    for (unsigned i = 0; i < 8; i++) if (p[WIFI_ROM_SIZE+i] != (uint8_t)"AP603WF1"[i]) return 0;
    if (le32(p+WIFI_ROM_SIZE+8) != 3 || le32(p+WIFI_ROM_SIZE+12)) return 0;
    size_t pos = WIFI_ROM_SIZE + 16;
    for (unsigned n = 0; n < 3; n++) {
        if (!padding(p,size,&pos) || size-pos < 72) return 0;
        for (unsigned i = 0; i < 32; i++) if (p[pos+i] != (uint8_t)names[n][i]) return 0;
        uint32_t length = le32(p+pos+32);
        if (!length || length > WIFI_INITRAMFS_MAX/2 || le32(p+pos+36)) return 0;
        const uint8_t *expected = p+pos+40;
        pos += 72;
        if (!padding(p,size,&pos) || length > size-pos) return 0;
        uint8_t digest[32];
        wifiFirmwareSHA256(p+pos,length,digest);
        for (unsigned i = 0; i < 32; i++) if (digest[i] != expected[i]) return 0;
        result.file[n].data = p+pos; result.file[n].size = length;
        pos += length;
    }
    if (!padding(p,size,&pos) || pos != size) return 0;
    *out = result;
    return 1;
}
static struct WiFiFirmwareFiles loaded;
static int available;
int WiFiFirmwareSetInitramfs(const void *image, size_t size)
{
#ifdef WIFI_FIRMWARE_DIR
    (void)image; (void)size;
    available = 0; /* Development builds use their embedded files. */
#else
    available = wifiFirmwareParse(image,size,&loaded);
#endif
    return available;
}
const struct WiFiFirmwareFiles *WiFiFirmwareGet(void) { return available ? &loaded : NULL; }
