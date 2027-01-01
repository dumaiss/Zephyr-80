/* TEST-ONLY: eight live FILE instances through the production driver and IOC. */
#include "kos.h"
#include "kos/errno.h"

static unsigned char buffer[173];
static int handles[8];
static unsigned int cursors[8];

static int read_next(unsigned char slot)
{
    unsigned int j;
    unsigned int offset = cursors[slot];
    if (read(handles[slot], buffer, sizeof(buffer)) != sizeof(buffer))
        return 1;
    for (j = 0; j < sizeof(buffer); ++j)
        if (buffer[j] != (unsigned char)((offset + j) * 13u + ((offset + j) >> 8) + 7u))
            return 1;
    cursors[slot] += sizeof(buffer);
    return 0;
}

int main(void)
{
    unsigned char i;
    unsigned int offset;
    int result;
    for (i = 0; i < 8; ++i) {
        handles[i] = open("/fs/CAP.BIN", KFS_O_READ);
        if (handles[i] < 0) goto fail;
        cursors[i] = i * 2048u + i * 37u;
        if (seek(handles[i], cursors[i], 0) != cursors[i]) goto fail;
    }
    if (open("/fs/CAP.BIN", KFS_O_READ) != -KOS_EMFILE) goto fail;
    for (offset = 0; offset < 2048; offset += 173u)
        for (i = 0; i < 8; ++i)
            if (read_next(i)) goto fail;
    for (i = 0; i < 8; ++i) {
        if (close(handles[i]) != 0) goto fail;
        handles[i] = open("/fs/CAP.BIN", KFS_O_READ);
        cursors[i] = i * 2048u + i * 37u;
        if (handles[i] < 0 || seek(handles[i], cursors[i], 0) != cursors[i] ||
            read_next(i)) goto fail;
    }
    for (i = 0; i < 8; ++i) {
        result = close(handles[i]);
        if (result != 0) goto fail;
    }
    printf("capacity: eight FILE cursors, ninth refusal, all-slot reuse PASS\r\n");
    return 0;
fail:
    printf("capacity: FAIL\r\n");
    return 1;
}
