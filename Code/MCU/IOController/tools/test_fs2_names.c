/* UNLINK and RENAME against open FS2 handles: src/fs2.c itself, built for the
 * PC with the firmware's FatFs on a disk image.  test_fs2_names.py makes the
 * image, runs this and checks the volume with fsck.fat afterwards. */
#include <stdio.h>
#include <string.h>

#include "fs2.h"
#include "sdfs.h"
#include "bulk_channel.h"
#include "fs_share.h"
#include "ff.h"
#include "diskio.h"

static FILE *image;
static FATFS volume;
static int checks, failures;

uint8_t fs_bulk_chunk[IOC_FS2_RUN_MAX];

DSTATUS disk_initialize(BYTE d) { (void)d; return 0; }
DSTATUS disk_status(BYTE d) { (void)d; return 0; }
DRESULT disk_read(BYTE d, BYTE *b, LBA_t s, UINT n)
{
    (void)d;
    fseek(image, (long)s * 512, SEEK_SET);
    return fread(b, 512, n, image) == n ? RES_OK : RES_ERROR;
}
DRESULT disk_write(BYTE d, const BYTE *b, LBA_t s, UINT n)
{
    (void)d;
    fseek(image, (long)s * 512, SEEK_SET);
    return fwrite(b, 512, n, image) == n ? RES_OK : RES_ERROR;
}
DRESULT disk_ioctl(BYTE d, BYTE c, void *b) { (void)d; (void)c; (void)b; return RES_OK; }
DWORD get_fattime(void) { return 0x5c210000uL; }

SdStatus sdfs_mount(FATFS **fs) { *fs = &volume; return SD_OK; }
bool sdfs_ready(void) { return true; }
void sdfs_invalidate(void) { fs2_media_invalidated(); }

static BulkCommitFn commit;
static uint8_t *into;
uint8_t bulk_channel_next_xfer_id(void) { return 1u; }
void bulk_channel_arm(const uint8_t *b, uint16_t l, uint8_t x, uint8_t t,
                      uint8_t s, uint8_t st)
{ (void)b; (void)l; (void)x; (void)t; (void)s; (void)st; }
void bulk_channel_arm_receive(uint8_t *b, uint16_t l, uint8_t x, uint8_t t,
                              uint8_t s, BulkCommitFn fn)
{ (void)l; (void)x; (void)t; (void)s; into = b; commit = fn; }

static IocFrame rq, rp;
static uint8_t *const arg = &rq.bytes[IOC_OFF_PAYLOAD];

static void check(int ok, const char *what)
{
    ++checks;
    if (!ok) {
        ++failures;
        printf("FAIL %s\n", what);
    }
}
static void name83(uint8_t *out, const char *n)
{
    int i = 0;
    memset(out, ' ', 11);
    for (; *n != '\0'; ++n) {
        if (*n == '.')
            i = 8;
        else
            out[i++] = (uint8_t)*n;
    }
}
static uint8_t call(void (*h)(const IocFrame *, IocFrame *))
{
    h(&rq, &rp);
    memset(&rq, 0, sizeof rq);
    return rp.bytes[IOC_OFF_STATUS];
}
static uint8_t named(void (*h)(const IocFrame *, IocFrame *), const char *n)
{ name83(arg, n); return call(h); }
static uint8_t renamed(const char *a, const char *b)
{ name83(arg, a); name83(arg + 11, b); return call(handler_fs2_rename); }
static uint16_t token(void)
{ return (uint16_t)(rp.bytes[IOC_OFF_PAYLOAD] | (rp.bytes[IOC_OFF_PAYLOAD + 1] << 8)); }
static uint16_t open_ro(const char *n)
{ return named(handler_fs2_open_ro, n) == 0u ? token() : 0u; }
static uint16_t open_rw(uint8_t mode, const char *n)
{ arg[0] = mode; name83(arg + 1, n); return call(handler_fs2_open_rw) == 0u ? token() : 0u; }
static void set_io(uint16_t t, uint32_t at, uint16_t n)
{
    int i;
    arg[0] = (uint8_t)t; arg[1] = (uint8_t)(t >> 8);
    for (i = 0; i < 4; ++i) arg[2 + i] = (uint8_t)(at >> (8 * i));
    arg[6] = (uint8_t)n; arg[7] = (uint8_t)(n >> 8);
}
/* Byte `i` of the content that `seed` stands for. */
static uint8_t byte_of(uint8_t seed, uint32_t i) { return (uint8_t)(seed + i * 7u + (i >> 8)); }
static uint8_t put(uint16_t t, uint8_t seed, uint32_t at, uint16_t n)
{
    uint8_t st;
    uint16_t i;
    set_io(t, at, n);
    st = call(handler_fs2_write);
    if (st != 0u) return st;
    for (i = 0u; i < n; ++i) into[i] = byte_of(seed, at + i);
    return commit();
}
static uint8_t get(uint16_t t, uint8_t seed, uint32_t at, uint16_t n)
{
    uint8_t st;
    uint16_t i;
    set_io(t, at, n);
    st = call(handler_fs2_read);
    if (st != 0u) return st;
    for (i = 0u; i < n; ++i)
        if (fs_bulk_chunk[i] != byte_of(seed, at + i)) return 0xEEu;
    return 0u;
}
static uint8_t shut(uint16_t t)
{ arg[0] = (uint8_t)t; arg[1] = (uint8_t)(t >> 8); return call(handler_fs2_close); }
static uint8_t unlink83(const char *n) { return named(handler_fs2_unlink, n); }

#define GONE IOC_STATUS_FS2_NO_HANDLE

int main(int argc, char **argv)
{
    uint16_t a, b, c, d, i;
    uint16_t more[IOC_FS2_FILE_SLOTS];
    DWORD before, after;
    FATFS *fs;

    if (argc != 2 || (image = fopen(argv[1], "r+b")) == NULL) return 2;
    setvbuf(image, NULL, _IONBF, 0);
    if (f_mount(&volume, "", 1) != FR_OK) return 2;
    fs2_init();
    f_getfree("", &before, &fs);

    /* The same name in two directories is two files. */
    check(named(handler_fs2_mkdir, "SUB") == 0u && named(handler_fs2_push, "SUB") == 0u, "MKDIR, PUSH");
    a = open_rw(1u, "D.BIN");
    check(a != 0u && put(a, 1u, 0u, 512u) == 0u && put(a, 1u, 512u, 512u) == 0u && shut(a) == 0u, "SUB/D.BIN");
    a = open_ro("D.BIN");
    call(handler_fs2_root);
    b = open_rw(1u, "W.BIN");               /* new, and nothing of it synced */
    check(b != 0u && put(b, 2u, 0u, 300u) == 0u, "W.BIN");
    c = open_rw(1u, "D.BIN");
    check(c != 0u && put(c, 3u, 0u, 512u) == 0u, "D.BIN");
    d = open_ro("D.BIN");

    /* Refused operations cost nothing. */
    check(renamed("D.BIN", "W.BIN") == IOC_STATUS_FS2_EXISTS, "RENAME onto W.BIN");
    check(unlink83("NONE") == IOC_STATUS_FS2_NOT_FOUND, "UNLINK NONE");
    check(named(handler_fs2_rmdir, "SUB") == IOC_STATUS_FS2_READ_ONLY, "RMDIR of a full directory");
    check(put(c, 3u, 512u, 512u) == 0u, "D.BIN writes after refusals");

    /* UNLINK closes both handles on D.BIN and no other. */
    check(unlink83("D.BIN") == 0u, "UNLINK D.BIN");
    check(put(c, 3u, 0u, 16u) == GONE && get(d, 3u, 0u, 16u) == GONE && shut(c) == GONE, "its handles are closed");
    check(get(a, 1u, 512u, 512u) == 0u, "SUB/D.BIN reads on");
    check(put(b, 2u, 300u, 512u) == 0u, "W.BIN writes on");

    /* Clusters are freed and used again while W.BIN grows. */
    for (i = 0u; i < 40u; ++i) {
        c = open_rw(2u, "T.TMP");
        check(c != 0u && put(c, (uint8_t)i, 0u, 512u) == 0u, "T.TMP");
        check(put(b, 2u, 812u + (uint32_t)i * 512u, 512u) == 0u, "W.BIN grows");
        check(renamed("T.TMP", "U.TMP") == 0u, "RENAME an open file");
        check(put(c, 0u, 512u, 16u) == GONE, "its handle is closed");
        c = open_ro("U.TMP");
        check(get(c, (uint8_t)i, 0u, 512u) == 0u, "U.TMP has the data");
        check(unlink83("U.TMP") == 0u && get(c, 0u, 0u, 1u) == GONE, "UNLINK U.TMP");
    }
    check(get(a, 1u, 0u, 512u) == 0u && shut(a) == 0u, "SUB/D.BIN to the end");
    check(shut(b) == 0u, "CLOSE W.BIN");
    b = open_ro("W.BIN");
    for (i = 0u; i < 41u; ++i)
        check(get(b, 2u, (uint32_t)i * 512u, 512u) == 0u, "W.BIN reads back");

    /* Every slot on one file: all close, and all come back. */
    a = open_ro("W.BIN"); c = open_ro("W.BIN"); d = open_ro("W.BIN");
    check(a != 0u && c != 0u && d != 0u, "four slots");
    for (i = 4u; i < IOC_FS2_FILE_SLOTS; ++i)
        check((more[i] = open_ro("W.BIN")) != 0u, "the other slots");
    check(open_ro("W.BIN") == 0u, "no slot beyond the last");
    check(unlink83("W.BIN") == 0u, "UNLINK W.BIN");
    check(get(a, 2u, 0u, 1u) == GONE && get(b, 2u, 0u, 1u) == GONE &&
          get(c, 2u, 0u, 1u) == GONE && get(d, 2u, 0u, 1u) == GONE, "four closed");
    for (i = 4u; i < IOC_FS2_FILE_SLOTS; ++i)
        check(get(more[i], 2u, 0u, 1u) == GONE, "the others closed");
    named(handler_fs2_push, "SUB");
    check(unlink83("D.BIN") == 0u, "UNLINK SUB/D.BIN");
    call(handler_fs2_root);
    check(named(handler_fs2_rmdir, "SUB") == 0u, "RMDIR SUB");
    f_getfree("", &after, &fs);
    check(before == after, "no cluster lost");

    f_mount(NULL, "", 0);
    fclose(image);
    printf("%d checks, %d failed\n", checks, failures);
    return failures != 0;
}
