/*
 * g800f_volte_patcher.c - Safe NV & Audio HAL patcher for Samsung Galaxy S5 mini (SM-G800F)
 *
 * Commands:
 *   patch-nv   <nv_data.bin> <nv_data.bin.md5> <backup_dir>
 *   restore-nv <nv_data.bin> <nv_data.bin.md5> <backup_dir>
 *   patch-audio <src_audio.so> <dst_audio.so>
 *
 * Zero proprietary blobs shipped; verifies all checksums & anchors before writing.
 */

#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* ---------------- Minimal RFC 1321 MD5 ---------------- */
typedef struct {
    uint32_t state[4];
    uint64_t count;
    uint8_t buf[64];
} md5_ctx_t;

static inline uint32_t rol32(uint32_t x, uint32_t n) { return (x << n) | (x >> (32 - n)); }

static void md5_transform(uint32_t state[4], const uint8_t block[64]) {
    static const uint32_t k[64] = {
        0xd76aa478,0xe8c7b756,0x242070db,0xc1bdceee,0xf57c0faf,0x4787c62a,0xa8304613,0xfd469501,
        0x698098d8,0x8b44f7af,0xffff5bb1,0x895cd7be,0x6b901122,0xfd987193,0xa679438e,0x49b40821,
        0xf61e2562,0xc040b340,0x265e5a51,0xe9b6c7aa,0xd62f105d,0x02441453,0xd8a1e681,0xe7d3fbc8,
        0x21e1cde6,0xc33707d6,0xf4d50d87,0x455a14ed,0xa9e3e905,0xfcefa3f8,0x676f02d9,0x8d2a4c8a,
        0xfffa3942,0x8771f681,0x6d9d6122,0xfde5380c,0xa4beea44,0x4bdecfa9,0xf6bb4b60,0xbebfbc70,
        0x289b7ec6,0xeaa127fa,0xd4ef3085,0x04881d05,0xd9d4d039,0xe6db99e5,0x1fa27cf8,0xc4ac5665,
        0xf4292244,0x432aff97,0xab9423a7,0xfc93a039,0x655b59c3,0x8f0ccc92,0xffeff47d,0x85845dd1,
        0x6fa87e4f,0xfe2ce6e0,0xa3014314,0x4e0811a1,0xf7537e82,0xbd3af235,0x2ad7d2bb,0xeb86d391
    };
    static const uint8_t s[64] = {
        7,12,17,22,7,12,17,22,7,12,17,22,7,12,17,22,
        5, 9,14,20,5, 9,14,20,5, 9,14,20,5, 9,14,20,
        4,11,16,23,4,11,16,23,4,11,16,23,4,11,16,23,
        6,10,15,21,6,10,15,21,6,10,15,21,6,10,15,21
    };
    uint32_t m[16];
    for (int i = 0; i < 16; i++) {
        m[i] = (uint32_t)block[i*4] | ((uint32_t)block[i*4+1] << 8) |
               ((uint32_t)block[i*4+2] << 16) | ((uint32_t)block[i*4+3] << 24);
    }
    uint32_t a = state[0], b = state[1], c = state[2], d = state[3];
    for (int i = 0; i < 64; i++) {
        uint32_t f, g;
        if (i < 16)      { f = (b & c) | ((~b) & d); g = i; }
        else if (i < 32) { f = (d & b) | ((~d) & c); g = (5*i + 1) & 15; }
        else if (i < 48) { f = b ^ c ^ d;            g = (3*i + 5) & 15; }
        else             { f = c ^ (b | (~d));       g = (7*i) & 15; }
        uint32_t tmp = d;
        d = c; c = b;
        b = b + rol32(a + f + k[i] + m[g], s[i]);
        a = tmp;
    }
    state[0] += a; state[1] += b; state[2] += c; state[3] += d;
}

static void md5_init(md5_ctx_t *ctx) {
    ctx->state[0] = 0x67452301; ctx->state[1] = 0xefcdab89;
    ctx->state[2] = 0x98badcfe; ctx->state[3] = 0x10325476;
    ctx->count = 0;
}

static void md5_update(md5_ctx_t *ctx, const uint8_t *data, size_t len) {
    size_t idx = (size_t)(ctx->count & 63);
    ctx->count += len;
    if (idx && idx + len >= 64) {
        memcpy(ctx->buf + idx, data, 64 - idx);
        md5_transform(ctx->state, ctx->buf);
        data += 64 - idx;
        len -= 64 - idx;
        idx = 0;
    }
    while (len >= 64) {
        md5_transform(ctx->state, data);
        data += 64;
        len -= 64;
    }
    if (len) memcpy(ctx->buf + idx, data, len);
}

static void md5_final(md5_ctx_t *ctx, uint8_t digest[16]) {
    uint64_t bits = ctx->count * 8;
    size_t idx = (size_t)(ctx->count & 63);
    uint8_t pad = 0x80;
    md5_update(ctx, &pad, 1);
    pad = 0x00;
    while ((ctx->count & 63) != 56) md5_update(ctx, &pad, 1);
    uint8_t lenbuf[8];
    for (int i = 0; i < 8; i++) lenbuf[i] = (uint8_t)(bits >> (i * 8));
    md5_update(ctx, lenbuf, 8);
    for (int i = 0; i < 4; i++) {
        digest[i*4+0] = (uint8_t)(ctx->state[i]);
        digest[i*4+1] = (uint8_t)(ctx->state[i] >> 8);
        digest[i*4+2] = (uint8_t)(ctx->state[i] >> 16);
        digest[i*4+3] = (uint8_t)(ctx->state[i] >> 24);
    }
}

static void samsung_nv_md5(const uint8_t *nv, size_t len, char hex_out[33]) {
    static const char salt[] = "Samsung_Android_RIL";
    md5_ctx_t ctx;
    uint8_t dig[16];
    md5_init(&ctx);
    md5_update(&ctx, nv, len);
    md5_update(&ctx, (const uint8_t *)salt, sizeof(salt) - 1);
    md5_final(&ctx, dig);
    static const char hx[] = "0123456789abcdef";
    for (int i = 0; i < 16; i++) {
        hex_out[i*2]   = hx[dig[i] >> 4];
        hex_out[i*2+1] = hx[dig[i] & 0xf];
    }
    hex_out[32] = '\0';
}

/* ---------------- File Helpers ---------------- */
static uint8_t *read_all(const char *path, size_t *out_len) {
    int fd = open(path, O_RDONLY);
    if (fd < 0) return NULL;
    struct stat st;
    if (fstat(fd, &st) < 0 || st.st_size < 0) { close(fd); return NULL; }
    size_t sz = (size_t)st.st_size;
    uint8_t *buf = malloc(sz ? sz : 1);
    if (!buf) { close(fd); return NULL; }
    size_t off = 0;
    while (off < sz) {
        ssize_t n = read(fd, buf + off, sz - off);
        if (n <= 0) { free(buf); close(fd); return NULL; }
        off += (size_t)n;
    }
    close(fd);
    *out_len = sz;
    return buf;
}

static int write_atomic(const char *path, const void *buf, size_t len, mode_t mode) {
    char tmp[512];
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, mode);
    if (fd < 0) return -1;
    const uint8_t *p = (const uint8_t *)buf;
    size_t off = 0;
    while (off < len) {
        ssize_t n = write(fd, p + off, len - off);
        if (n <= 0) { close(fd); unlink(tmp); return -1; }
        off += (size_t)n;
    }
    fsync(fd);
    close(fd);
    if (chmod(tmp, mode) < 0) { unlink(tmp); return -1; }
    if (rename(tmp, path) < 0) { unlink(tmp); return -1; }
    return 0;
}

static inline uint16_t rd16(const uint8_t *p) { return (uint16_t)p[0] | ((uint16_t)p[1] << 8); }
static inline uint32_t rd32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static inline void wr16(uint8_t *p, uint16_t v) { p[0] = v & 0xff; p[1] = v >> 8; }

static uint16_t erig_sum16(const uint8_t *nv, uint32_t sz) {
    uint32_t sum = 0;
    for (uint32_t i = 0; i < sz; i += 2) sum += rd16(nv + 20 + i);
    return (uint16_t)(sum & 0xffff);
}

/* ---------------- Shannon 222 NV Patch / Restore ---------------- */
#define NV_EXPECTED_SIZE  2097152u
#define ERIG_EXPECTED_SZ  0x1ab54u
#define OFF_UE_CAT        0x425fu
#define OFF_FGI_PRESENT   0x43b8u
#define OFF_FGI03         0x43bbu
#define OFF_FGI06         0x43beu
#define OFF_FGI07         0x43bfu
#define OFF_VOICE_DOM     0x4a75u

static int do_nv(const char *nv_path, const char *md5_path, const char *bak_dir, int restore) {
    size_t nv_len = 0, md5_len = 0;
    uint8_t *nv = read_all(nv_path, &nv_len);
    if (!nv || nv_len != NV_EXPECTED_SIZE) {
        fprintf(stderr, "ERROR: cannot read %s or unexpected size (%zu)\n", nv_path, nv_len);
        free(nv);
        return 1;
    }
    uint8_t *md5_raw = read_all(md5_path, &md5_len);
    if (!md5_raw || md5_len < 32) {
        fprintf(stderr, "ERROR: cannot read %s\n", md5_path);
        free(nv); free(md5_raw);
        return 1;
    }

    char calc_md5[33];
    samsung_nv_md5(nv, nv_len, calc_md5);
    if (strncasecmp((const char *)md5_raw, calc_md5, 32) != 0) {
        fprintf(stderr, "ERROR: existing nv_data.bin.md5 mismatch! Aborting safely.\n");
        free(nv); free(md5_raw);
        return 2;
    }

    if (memcmp(nv, "ERIG", 4) != 0 || rd16(nv + 4) != 1) {
        fprintf(stderr, "ERROR: unexpected ERIG header magic/version! Aborting safely.\n");
        free(nv); free(md5_raw);
        return 3;
    }
    uint32_t sz = rd32(nv + 12);
    if (sz != ERIG_EXPECTED_SZ) {
        fprintf(stderr, "ERROR: ERIG payload size 0x%x != expected 0x%x! Aborting safely.\n", sz, ERIG_EXPECTED_SZ);
        free(nv); free(md5_raw);
        return 4;
    }
    uint16_t stored_sum = rd16(nv + 20 + sz);
    uint16_t calc_sum = erig_sum16(nv, sz);
    if (stored_sum != calc_sum) {
        fprintf(stderr, "ERROR: ERIG tail sum16 mismatch (0x%04x != 0x%04x)! Aborting safely.\n", stored_sum, calc_sum);
        free(nv); free(md5_raw);
        return 5;
    }
    if (nv[OFF_UE_CAT] != 4 || nv[OFF_FGI_PRESENT] != 1) {
        fprintf(stderr, "ERROR: NV anchor check failed (UE_CAT=%u FGI_PRESENT=%u)! Aborting safely.\n",
                nv[OFF_UE_CAT], nv[OFF_FGI_PRESENT]);
        free(nv); free(md5_raw);
        return 6;
    }

    if (!restore) {
        /* Backup original nv_data.bin + md5 + 4 original bytes if backup doesn't exist yet */
        if (bak_dir && bak_dir[0]) {
            mkdir(bak_dir, 0700);
            char b_nv[512], b_md5[512], b_orig[512];
            snprintf(b_nv, sizeof(b_nv), "%s/nv_data.bin", bak_dir);
            snprintf(b_md5, sizeof(b_md5), "%s/nv_data.bin.md5", bak_dir);
            snprintf(b_orig, sizeof(b_orig), "%s/orig_volte_nv.txt", bak_dir);
            if (access(b_nv, F_OK) != 0) {
                write_atomic(b_nv, nv, nv_len, 0600);
                write_atomic(b_md5, md5_raw, 32, 0600);
                char info[128];
                int n = snprintf(info, sizeof(info), "%u %u %u %u\n",
                                 nv[OFF_FGI03], nv[OFF_FGI06], nv[OFF_FGI07], nv[OFF_VOICE_DOM]);
                write_atomic(b_orig, info, (size_t)n, 0600);
                printf("Backed up untouched NV to %s\n", bak_dir);
            }
        }
        if (nv[OFF_FGI03] == 1 && nv[OFF_FGI06] == 1 && nv[OFF_FGI07] == 1 && nv[OFF_VOICE_DOM] == 3) {
            printf("NV VoLTE flags already enabled (FGI03=1 FGI06=1 FGI07=1 VoiceDomainPref=3).\n");
            free(nv); free(md5_raw);
            return 0;
        }
        nv[OFF_FGI03]     = 1;
        nv[OFF_FGI06]     = 1;
        nv[OFF_FGI07]     = 1;
        nv[OFF_VOICE_DOM] = 3;
    } else {
        unsigned o3 = 0, o6 = 0, o7 = 0, ov = 0;
        if (bak_dir && bak_dir[0]) {
            char b_orig[512];
            snprintf(b_orig, sizeof(b_orig), "%s/orig_volte_nv.txt", bak_dir);
            FILE *fp = fopen(b_orig, "r");
            if (fp) {
                if (fscanf(fp, "%u %u %u %u", &o3, &o6, &o7, &ov) != 4) { o3 = o6 = o7 = ov = 0; }
                fclose(fp);
            }
        }
        nv[OFF_FGI03]     = (uint8_t)o3;
        nv[OFF_FGI06]     = (uint8_t)o6;
        nv[OFF_FGI07]     = (uint8_t)o7;
        nv[OFF_VOICE_DOM] = (uint8_t)ov;
    }

    uint16_t wc = rd16(nv + 6);
    wr16(nv + 6, (uint16_t)(wc + 1));
    uint16_t new_sum = erig_sum16(nv, sz);
    wr16(nv + 20 + sz, new_sum);

    char new_md5[33];
    samsung_nv_md5(nv, nv_len, new_md5);

    struct stat st;
    int have_st = (stat(nv_path, &st) == 0);
    if (write_atomic(nv_path, nv, nv_len, 0700) != 0 ||
        write_atomic(md5_path, new_md5, 32, 0700) != 0) {
        fprintf(stderr, "ERROR: failed writing %s or %s (%s)\n", nv_path, md5_path, strerror(errno));
        free(nv); free(md5_raw);
        return 7;
    }
    if (have_st) {
        chown(nv_path, st.st_uid, st.st_gid);
        chown(md5_path, st.st_uid, st.st_gid);
    }
    printf("%s NV OK: sum16=0x%04x->0x%04x md5=%s\n", restore ? "Restored" : "Patched", stored_sum, new_sum, new_md5);
    free(nv); free(md5_raw);
    return 0;
}

/* ---------------- Dynamic Audio HAL Patcher ---------------- */
static int do_patch_audio(const char *src_path, const char *dst_path) {
    size_t len = 0;
    uint8_t *buf = read_all(src_path, &len);
    if (!buf || len < 4096) {
        fprintf(stderr, "ERROR: cannot read %s\n", src_path);
        free(buf);
        return 1;
    }

    /*
     * Exact Thumb-2 CallState handler signature in AudioHardwareTinyALSA::setParameters:
     *   29 99        ldr    r1, [sp, #0xa4]
     *   08 07        lsls   r0, r1, #0x1c
     *   1a d0        beq    +0x34
     *   c1 f3 40 01  ubfx   r1, r1, #0x1, #0x1
     *   04 f5 00 36  add.w  r6, r4, #0x20000
     *   96 f8 94 00  ldrb.w r0, [r6, #0x94]
     *   86 f8 94 10  strb.w r1, [r6, #0x94]
     */
    static const uint8_t sig[] = {
        0x29,0x99, 0x08,0x07, 0x1a,0xd0,
        0xc1,0xf3,0x40,0x01, 0x04,0xf5,0x00,0x36,
        0x96,0xf8,0x94,0x00, 0x86,0xf8,0x94,0x10
    };

    size_t match_off = 0;
    int matches = 0;
    for (size_t i = 0x20; i + sizeof(sig) + 0x50 < len; i += 2) {
        if (memcmp(buf + i, sig, sizeof(sig)) == 0) {
            match_off = i;
            matches++;
        }
    }
    if (matches != 1) {
        fprintf(stderr, "ERROR: expected 1 CallState signature in %s, found %d\n", src_path, matches);
        free(buf);
        return 2;
    }

    /* Verify log call block immediately preceding sig (-0x14 bytes) */
    size_t patch_off = match_off - 0x14;
    if (buf[patch_off] != 0xdf || buf[patch_off+1] != 0xf8 ||
        buf[patch_off+4] != 0x04 || buf[patch_off+5] != 0x20 ||
        buf[patch_off+14] != 0x29 || buf[patch_off+15] != 0x9b) {
        fprintf(stderr, "ERROR: unexpected prelude bytes before CallState at 0x%zx\n", patch_off);
        free(buf);
        return 3;
    }

    /* Verify tst.w r1, #0xf00; beq <target> at match_off + 0x3e (0x135bc) */
    size_t tst_off = match_off + 0x3e;
    if (buf[tst_off] != 0x11 || buf[tst_off+1] != 0xf4 ||
        buf[tst_off+2] != 0x70 || buf[tst_off+3] != 0x6f ||
        buf[tst_off+5] != 0xd0) {
        fprintf(stderr, "ERROR: unexpected VoLTE tst.w/beq at 0x%zx\n", tst_off);
        free(buf);
        return 4;
    }
    /* Compute merge target from beq imm8 at tst_off + 4 */
    size_t beq_pc = tst_off + 4;
    int8_t beq_imm8 = (int8_t)buf[beq_pc];
    size_t merge_target = (size_t)((ssize_t)(beq_pc + 4) + ((ssize_t)beq_imm8 << 1));

    /* Compute Thumb-2 T3 bne.w at patch_off + 6 -> merge_target */
    size_t br_pc = patch_off + 6;
    ssize_t rel = (ssize_t)merge_target - (ssize_t)(br_pc + 4);
    if (rel <= 0 || rel >= 4096 || (rel & 1)) {
        fprintf(stderr, "ERROR: branch offset %zd out of range\n", rel);
        free(buf);
        return 5;
    }
    uint32_t imm11 = ((uint32_t)rel >> 1) & 0x7ffu;
    uint16_t hw1 = 0xf040u;          /* S=0, cond=0001 (NE), imm6=0 */
    uint16_t hw2 = (uint16_t)(0x8000u | imm11); /* J1=0, J2=0, imm11 */

    /* Write: ldr r1,[sp,#0xa4]; tst.w r1,#0xf00; bne.w merge_target; nop*5 */
    uint8_t patch[20] = {
        0x29, 0x99,
        0x11, 0xf4, 0x70, 0x6f,
        (uint8_t)(hw1 & 0xff), (uint8_t)(hw1 >> 8),
        (uint8_t)(hw2 & 0xff), (uint8_t)(hw2 >> 8),
        0x00, 0xbf, 0x00, 0xbf, 0x00, 0xbf, 0x00, 0xbf, 0x00, 0xbf
    };
    memcpy(buf + patch_off, patch, sizeof(patch));

    if (write_atomic(dst_path, buf, len, 0644) != 0) {
        fprintf(stderr, "ERROR: failed writing %s (%s)\n", dst_path, strerror(errno));
        free(buf);
        return 6;
    }
    printf("Patched audio HAL OK: CallState@0x%zx -> merge@0x%zx (rel=+0x%zx)\n",
           patch_off, merge_target, (size_t)rel);
    free(buf);
    return 0;
}

int main(int argc, char **argv) {
    if (argc == 5 && strcmp(argv[1], "patch-nv") == 0) {
        return do_nv(argv[2], argv[3], argv[4], 0);
    }
    if (argc == 5 && strcmp(argv[1], "restore-nv") == 0) {
        return do_nv(argv[2], argv[3], argv[4], 1);
    }
    if (argc == 4 && strcmp(argv[1], "patch-audio") == 0) {
        return do_patch_audio(argv[2], argv[3]);
    }
    fprintf(stderr, "Usage:\n"
                    "  %s patch-nv <nv_data.bin> <nv_data.bin.md5> <backup_dir>\n"
                    "  %s restore-nv <nv_data.bin> <nv_data.bin.md5> <backup_dir>\n"
                    "  %s patch-audio <src_audio.so> <dst_audio.so>\n",
            argv[0], argv[0], argv[0]);
    return 1;
}
