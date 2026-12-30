#!/usr/bin/env python3
"""
Streaming raw-ext4 -> Android sparse image (0xED26FF3A) converter & verifier.

Why this exists:
  Standard `img2simg` requires 2x the uncompressed rootfs size on disk
  (writing the full `.simg` alongside the raw `.img`). On a ~13 GB Armada OS
  rootfs this peaks at ~26 GB before compression.

  `raw2simg-stream.py` does a fast read-only Pass 1 to compute exact sparse
  chunk metadata (zero extra disk), then streams the valid Android sparse
  image directly to stdout (e.g. into `zstd | split`). With `--punch-holes`,
  Pass 2 frees already-streamed 64 MiB slabs of the raw ext4 file via Linux
  `fallocate(FALLOC_FL_PUNCH_HOLE | FALLOC_FL_KEEP_SIZE)` so disk usage
  monotonically decreases while streaming.

  `--verify` validates a sparse stream on stdin (zero disk): sparse header,
  every chunk header & length, total_blks, total_chunks, and ext4 superblock
  magic (0xEF53) + volume label at offset 1024.
"""

import ctypes
import ctypes.util
import os
import struct
import sys

SPARSE_MAGIC = 0xED26FF3A
SPARSE_HDR_FMT = "<IHHHHIIII"
SPARSE_HDR_SZ = 28
CHUNK_HDR_FMT = "<HHII"
CHUNK_HDR_SZ = 12

CHUNK_TYPE_RAW = 0xCAC1
CHUNK_TYPE_FILL = 0xCAC2
CHUNK_TYPE_DONT_CARE = 0xCAC3

BLK_SZ = 4096
ZERO_BLK = b"\x00" * BLK_SZ
MAX_RAW_BLKS = 16384  # 64 MiB per RAW chunk (safe for uint32 & fastboot resparse)
READ_SLAB_BLKS = 1024  # 4 MiB read buffer

FALLOC_FL_KEEP_SIZE = 0x01
FALLOC_FL_PUNCH_HOLE = 0x02


def _get_fallocate():
    libc_name = ctypes.util.find_library("c") or "libc.so.6"
    libc = ctypes.CDLL(libc_name, use_errno=True)
    fn = getattr(libc, "fallocate", None)
    if fn is None:
        return None
    fn.argtypes = [ctypes.c_int, ctypes.c_int, ctypes.c_int64, ctypes.c_int64]
    fn.restype = ctypes.c_int
    return fn


def scan_chunks(path: str, blk_sz: int = BLK_SZ):
    sz = os.path.getsize(path)
    if sz == 0 or (sz % blk_sz) != 0:
        raise ValueError(f"Image size {sz} must be a non-zero multiple of {blk_sz}")
    total_blks = sz // blk_sz
    chunks = []  # list of (chunk_type, count_blks)
    cur_type = None
    cur_count = 0

    def flush():
        nonlocal cur_type, cur_count
        if cur_count > 0:
            chunks.append((cur_type, cur_count))
            cur_type = None
            cur_count = 0

    zero_blk = b"\x00" * blk_sz
    slab_bytes = READ_SLAB_BLKS * blk_sz

    with open(path, "rb") as f:
        blk_idx = 0
        while True:
            buf = f.read(slab_bytes)
            if not buf:
                break
            mv = memoryview(buf)
            n = len(buf) // blk_sz
            for i in range(n):
                off = i * blk_sz
                is_zero = (mv[off : off + blk_sz] == zero_blk)
                # Keep block 0..511 (first 2 MiB: ext4 superblock + group 0) explicit
                # via FILL(0) rather than DONT_CARE so stale partition bytes are zeroed.
                if is_zero:
                    t = CHUNK_TYPE_FILL if blk_idx < 512 else CHUNK_TYPE_DONT_CARE
                else:
                    t = CHUNK_TYPE_RAW

                if t == cur_type:
                    if t == CHUNK_TYPE_RAW and cur_count >= MAX_RAW_BLKS:
                        flush()
                        cur_type = t
                        cur_count = 1
                    else:
                        cur_count += 1
                else:
                    flush()
                    cur_type = t
                    cur_count = 1
                blk_idx += 1
    flush()
    return total_blks, chunks


def stream_sparse(path: str, punch_holes: bool = False):
    total_blks, chunks = scan_chunks(path, BLK_SZ)
    raw_blks = sum(c for t, c in chunks if t == CHUNK_TYPE_RAW)
    fill_blks = sum(c for t, c in chunks if t == CHUNK_TYPE_FILL)
    dc_blks = sum(c for t, c in chunks if t == CHUNK_TYPE_DONT_CARE)
    sys.stderr.write(
        f"raw2simg-stream: total={total_blks} blks ({total_blks * BLK_SZ / (1024**3):.2f} GiB), "
        f"chunks={len(chunks)} (raw={raw_blks}, fill0={fill_blks}, dontcare={dc_blks})\n"
    )
    sys.stderr.flush()

    fallocate_fn = _get_fallocate() if punch_holes else None
    open_mode = "r+b" if (punch_holes and fallocate_fn is not None) else "rb"
    out = sys.stdout.buffer

    # Emit 28-byte Android sparse file header
    out.write(
        struct.pack(
            SPARSE_HDR_FMT,
            SPARSE_MAGIC,
            1,
            0,
            SPARSE_HDR_SZ,
            CHUNK_HDR_SZ,
            BLK_SZ,
            total_blks,
            len(chunks),
            0,
        )
    )

    punch_granularity = 64 * 1024 * 1024  # 64 MiB
    punched_up_to = 0

    with open(path, open_mode) as f:
        fd = f.fileno()
        pos = 0
        for ctype, cblks in chunks:
            cbytes = cblks * BLK_SZ
            if ctype == CHUNK_TYPE_RAW:
                out.write(struct.pack(CHUNK_HDR_FMT, CHUNK_TYPE_RAW, 0, cblks, CHUNK_HDR_SZ + cbytes))
                f.seek(pos)
                rem = cbytes
                while rem > 0:
                    data = f.read(min(rem, 4 * 1024 * 1024))
                    if not data:
                        raise EOFError(f"Unexpected EOF at {pos}")
                    out.write(data)
                    rem -= len(data)
            elif ctype == CHUNK_TYPE_FILL:
                out.write(struct.pack(CHUNK_HDR_FMT, CHUNK_TYPE_FILL, 0, cblks, CHUNK_HDR_SZ + 4))
                out.write(b"\x00\x00\x00\x00")
            elif ctype == CHUNK_TYPE_DONT_CARE:
                out.write(struct.pack(CHUNK_HDR_FMT, CHUNK_TYPE_DONT_CARE, 0, cblks, CHUNK_HDR_SZ))
            else:
                raise ValueError(f"Unknown chunk type {ctype:#x}")

            pos += cbytes
            if fallocate_fn is not None and (pos - punched_up_to) >= punch_granularity:
                punch_len = ((pos - punched_up_to) // BLK_SZ) * BLK_SZ
                if punch_len > 0:
                    fallocate_fn(fd, FALLOC_FL_PUNCH_HOLE | FALLOC_FL_KEEP_SIZE, punched_up_to, punch_len)
                    punched_up_to += punch_len

        if fallocate_fn is not None and pos > punched_up_to:
            fallocate_fn(fd, FALLOC_FL_PUNCH_HOLE | FALLOC_FL_KEEP_SIZE, punched_up_to, pos - punched_up_to)

    out.flush()


def _read_exact(stream, n: int) -> bytes:
    buf = bytearray()
    while len(buf) < n:
        chunk = stream.read(n - len(buf))
        if not chunk:
            raise EOFError(f"Expected {n} bytes, got {len(buf)}")
        buf.extend(chunk)
    return bytes(buf)


def verify_sparse_stdin():
    inp = sys.stdin.buffer
    hdr = _read_exact(inp, SPARSE_HDR_SZ)
    magic, maj, minv, fhdr_sz, chdr_sz, blk_sz, total_blks, total_chunks, csum = struct.unpack(
        SPARSE_HDR_FMT, hdr
    )
    assert magic == SPARSE_MAGIC, f"Bad sparse magic: {magic:#x}"
    assert maj == 1 and minv == 0, f"Unexpected sparse version {maj}.{minv}"
    assert fhdr_sz == SPARSE_HDR_SZ and chdr_sz == CHUNK_HDR_SZ, "Unexpected header sizes"
    assert blk_sz == BLK_SZ, f"Unexpected block size {blk_sz}"

    blk_cursor = 0
    block0 = None

    for idx in range(total_chunks):
        chdr = _read_exact(inp, CHUNK_HDR_SZ)
        ctype, rsv, cblks, tot_sz = struct.unpack(CHUNK_HDR_FMT, chdr)
        assert rsv == 0, f"Chunk {idx}: non-zero reserved {rsv}"
        payload_sz = tot_sz - CHUNK_HDR_SZ
        if ctype == CHUNK_TYPE_RAW:
            assert payload_sz == cblks * blk_sz, f"Chunk {idx}: RAW payload mismatch"
            rem = payload_sz
            if blk_cursor == 0 and rem >= blk_sz:
                block0 = _read_exact(inp, blk_sz)
                rem -= blk_sz
            while rem > 0:
                got = inp.read(min(rem, 4 * 1024 * 1024))
                if not got:
                    raise EOFError(f"Chunk {idx}: truncated RAW payload")
                rem -= len(got)
        elif ctype == CHUNK_TYPE_FILL:
            assert payload_sz == 4, f"Chunk {idx}: FILL payload must be 4 bytes"
            fill = _read_exact(inp, 4)
            if blk_cursor == 0:
                block0 = fill * (blk_sz // 4)
        elif ctype == CHUNK_TYPE_DONT_CARE:
            assert payload_sz == 0, f"Chunk {idx}: DONT_CARE payload must be 0"
            if blk_cursor == 0:
                block0 = ZERO_BLK
        else:
            raise ValueError(f"Chunk {idx}: unknown type {ctype:#x}")
        blk_cursor += cblks

    assert blk_cursor == total_blks, f"Block count mismatch: {blk_cursor} != {total_blks}"
    trailing = inp.read(1)
    assert not trailing, "Unexpected trailing bytes after final sparse chunk"

    assert block0 is not None and len(block0) == blk_sz, "Missing block 0"
    ext4_magic = struct.unpack_from("<H", block0, 1024 + 0x38)[0]
    vol_label = block0[1024 + 0x78 : 1024 + 0x88].split(b"\x00", 1)[0].decode("ascii", errors="replace")
    assert ext4_magic == 0xEF53, f"Bad ext4 superblock magic in block 0: {ext4_magic:#x}"

    print(
        f"SPARSE_VERIFY_OK: {total_blks} blks ({total_blks * blk_sz / (1024**3):.2f} GiB), "
        f"{total_chunks} chunks, ext4_magic=0x{ext4_magic:04x}, label='{vol_label}'"
    )


def main():
    args = sys.argv[1:]
    if args == ["--verify"]:
        verify_sparse_stdin()
        return
    punch = False
    paths = []
    for a in args:
        if a == "--punch-holes":
            punch = True
        else:
            paths.append(a)
    if len(paths) != 1:
        sys.stderr.write("Usage: raw2simg-stream.py [--punch-holes] <raw.img>  |  raw2simg-stream.py --verify\n")
        sys.exit(2)
    stream_sparse(paths[0], punch_holes=punch)


if __name__ == "__main__":
    main()
