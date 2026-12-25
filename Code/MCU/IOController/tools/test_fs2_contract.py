#!/usr/bin/env python3
"""Check that every FS2 v1 command is admitted and dispatched consistently."""
from pathlib import Path
import re

root = Path(__file__).resolve().parents[1]
header = (root / "include/ioc_frame.h").read_text()
dispatch = (root / "src/dispatch.c").read_text()
sync = (root / "src/external_sync.c").read_text()
fs2 = (root / "src/fs2.c").read_text()
share = (root / "src/fs_share.c").read_text()

commands = re.findall(r"#define (CMD_FS2_[A-Z0-9_]+)\s+0x[0-9A-Fa-f]+", header)
assert commands == ["CMD_FS2_CAPS", "CMD_FS2_GENERATION", "CMD_FS2_RESET",
                    "CMD_FS2_ROOT", "CMD_FS2_PUSH", "CMD_FS2_OPEN_RO",
                    "CMD_FS2_READ", "CMD_FS2_CLOSE", "CMD_FS2_OPENDIR",
                    "CMD_FS2_READDIR", "CMD_FS2_CLOSEDIR", "CMD_FS2_STAT",
                    "CMD_FS2_SPACE", "CMD_FS2_OPEN_RW", "CMD_FS2_WRITE",
                    "CMD_FS2_SYNC", "CMD_FS2_TRUNCATE", "CMD_FS2_UNLINK",
                    "CMD_FS2_RENAME", "CMD_FS2_MKDIR", "CMD_FS2_RMDIR",
                    "CMD_FS2_READ_RUN"]
for command in commands:
    assert f"case {command}:" in dispatch, f"{command} is not dispatched"
assert "value >= CMD_FS2_CAPS && value <= CMD_FS2_READ_RUN" in sync
assert "static uint8_t chunk[IOC_FS2_CHUNK_MAX]" not in fs2
assert "#define chunk fs_bulk_chunk" in fs2
assert "reply->bytes[IOC_OFF_FS2_OPEN_ATTR] = 0u;" in fs2
assert "reply->bytes[IOC_OFF_FS2_DIRENT_ATTR] = info.fattrib & AM_DIR;" in fs2
assert "reply->bytes[IOC_OFF_FS2_STAT_ATTR] = info.fattrib & AM_DIR;" in fs2
# One staging buffer: a chunk uses the first IOC_FS_CHUNK_MAX bytes, a
# CMD_FS2_READ_RUN run all of it, read whole before READY is sent.
assert "uint8_t fs_bulk_chunk[IOC_FS2_RUN_MAX]" in share
assert "IOC_FS2_CAP_READ_RUN" in fs2
assert "f_read(&file->fil, chunk, (UINT)length, &got);" in fs2
assert "IOC_FS2_FILE_SLOTS               4u" in header
assert "IOC_FS2_DIR_SLOTS                1u" in header
assert "IOC_OFF_FS2_SPACE_FREE_KIB" in header
assert "IOC_OFF_FS2_SPACE_TOTAL_KIB" in header
assert "IOC_FS2_SPACE_REPLY_LEN           16u" in header
assert "kibibyte_count(free_clusters, cluster_bytes)" in fs2
assert "IOC_FS2_STATUS_STALE" not in header  # status spelling is FS2_STALE
assert "IOC_STATUS_FS2_STALE" in header
# A namespace mutation on a path some handle still holds open corrupts the
# volume, because FF_FS_LOCK is 0 and FatFs does not police it.
# Only the handles on that file close; the others stay good.
assert "close_all_files" not in fs2
assert fs2.count("status = find_named_files(") == 2, "unlink and rename must both look for handles"
assert fs2.count("close_named_files(named);") == 2, "unlink and rename must both close them"
print("PASS: FS2 v1 commands (and READ_RUN) admitted/dispatched, 4 FIL + 1 DIR, "
      "shared bulk staging, namespace ops close the handles on their file only")
