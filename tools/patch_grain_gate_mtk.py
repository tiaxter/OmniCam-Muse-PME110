"""Master 颗粒 for filters without stock grain, on the PME110's (MediaTek) own libAlgoInterface.so.

The same idea as patch_grain_gate.py (Snapdragon): MasterGrain marks a filter that should get grain
anyway with a negative filter_grain_amount, which a stock capture never sends.

1. setMesheFilterParam: every grain branch meets at JOIN. With a negative amount the trampoline makes
   it positive and enters the blackandwhite/positive block, which reads every grain parameter from the
   metadata and comes back to JOIN.
2. doFilterProcessV2 skips the filter node when the filter type is empty (标准) and no other effect is
   on. With a negative amount the node is processed, without a LUT.

Works on the factory library only (checked by build id and by the instructions it replaces). The output is
module/patches/libAlgoInterface.json: the bytes written here and the SHA-256 of the file they are for. While
the module is flashed, LibraryPatch.java applies it to the phone's own library, so the library itself is
never part of the repository or of the module.

  python3 tools/patch_grain_gate_mtk.py <factory libAlgoInterface.so> <output.json>
"""
from __future__ import annotations

import hashlib
import json
import struct
import sys
from pathlib import Path

BUILD_ID = "b73b7dea"      # camera 7.006.304 (first bytes)

JOIN = 0xF94614            # ldrb w9, [x23]
JOIN_ORIGINAL = 0x394002E9
GRAIN_BLOCK = 0xF93E08     # blackandwhite / positive block, at its effect API check
GRAIN_BLOCK_KEY = 0x8110   # x25 in that block: offset of the metadata pointer

SKIP = 0xF97288            # cbnz w11, PROCESS; then cbnz x8, PROCESS
SKIP_ORIGINAL = (0x3500094B, 0xB5000928)
PROCESS = 0xF973B0
AFTER_SKIP = 0xF97290
READ_FLOAT = 0xA5E97C      # x0 metadata, x1 key (std::string), s0 default
KEY = 0x1F10EC             # "filter_grain_amount"

CAVE = 0x1FC2A00           # zeros between the code and the next segment
CAVE_END = 0x1FC3000       # same page as the end of the code


def build_id(data: bytes) -> str:
    at = data.find(b"\x04\0\0\0\x14\0\0\0\x03\0\0\0GNU\0")
    if at < 0:
        at = data.find(b"\x04\0\0\0\x10\0\0\0\x03\0\0\0GNU\0")
    return data[at + 16:at + 36].hex() if at >= 0 else ""


def branch(src: int, dst: int, link: bool = False) -> int:
    return (0x94000000 if link else 0x14000000) | (((dst - src) >> 2) & 0x3FFFFFF)


def cond(base: int, src: int, dst: int) -> int:
    return base | ((((dst - src) >> 2) & 0x7FFFF) << 5)


def adrp(src: int, dst: int, rd: int) -> int:
    pages = (dst >> 12) - (src >> 12)
    return 0x90000000 | ((pages & 3) << 29) | (((pages >> 2) & 0x7FFFF) << 5) | rd


def patch(source: bytes) -> bytes:
    data = bytearray(source)
    word = lambda at: struct.unpack_from("<I", data, at)[0]  # noqa: E731
    if not build_id(source).startswith(BUILD_ID):
        raise SystemExit(f"not the library this patch is for (build id {build_id(source) or 'unknown'})")
    if (word(JOIN) != JOIN_ORIGINAL or (word(SKIP), word(SKIP + 4)) != SKIP_ORIGINAL
            or data[KEY:KEY + 20] != b"filter_grain_amount\0" or any(data[CAVE:CAVE_END])):
        raise SystemExit("unexpected code at the patch points")

    a = CAVE
    code = [
        0xBD4073E0,                            # ldr  s0, [sp, #0x70]   filter_grain_amount
        0x1E202008,                            # fcmp s0, #0.0
        cond(0x54000004, a + 8, a + 20),       # b.mi force
        JOIN_ORIGINAL,                         # ldrb w9, [x23]
        branch(a + 16, JOIN + 4),
        0x1E214000,                            # force: fneg s0, s0
        0xBD0073E0,                            # str  s0, [sp, #0x70]
        0x52800019 | (GRAIN_BLOCK_KEY << 5),   # mov  w25, #0x8110
        branch(a + 32, GRAIN_BLOCK),
    ]
    b = a + 4 * len(code)
    process = b + 4 * 17
    code += [
        cond(0x3500000B, b, process + 4),      # cbnz w11, PROCESS, w12 as it is
        cond(0xB5000008, b + 4, process + 4),  # cbnz x8, PROCESS
        adrp(b + 8, KEY, 9),
        0x91000129 | ((KEY & 0xFFF) << 10),    # add  x9, x9, :lo12:KEY
        0xF9408B20,                            # ldr  x0, [x25, #0x110]
        0x3DC00120,                            # ldr  q0, [x9]
        0x528004C8,                            # mov  w8, #0x26         short string, 19 characters
        0x390002A8,                            # strb w8, [x21]         x21 = sp + 0x2c8, not used yet
        0x3C8012A0,                            # stur q0, [x21, #1]
        0xB9401128,                            # ldr  w8, [x9, #0x10]   "unt\\0"
        0xB80112A8,                            # stur w8, [x21, #0x11]
        0xAA1503E1,                            # mov  x1, x21
        0x2F00E400,                            # movi d0, #0
        branch(b + 52, READ_FLOAT, link=True),
        0x1E202008,                            # fcmp s0, #0.0
        cond(0x54000004, b + 60, process),     # b.mi process
        branch(b + 64, AFTER_SKIP),
        0x2A1F03EC,                            # process: mov w12, wzr, lost in the call
        branch(process + 4, PROCESS),
    ]
    assert CAVE + 4 * len(code) <= CAVE_END
    struct.pack_into(f"<{len(code)}I", data, CAVE, *code)
    struct.pack_into("<I", data, JOIN, branch(JOIN, a))
    struct.pack_into("<I", data, SKIP, branch(SKIP, b))

    # the code segment has to cover the new instructions
    phoff, = struct.unpack_from("<Q", data, 0x20)
    size, count = struct.unpack_from("<HH", data, 0x36)
    for at in range(phoff, phoff + size * count, size):
        kind, flags, offset, vaddr = struct.unpack_from("<IIQQ", data, at)
        if kind == 1 and flags & 1:
            if offset != vaddr:
                raise SystemExit("unexpected code segment")
            struct.pack_into("<QQ", data, at + 0x20, CAVE_END - offset, CAVE_END - offset)
            return bytes(data)
    raise SystemExit("no code segment")


def edits(source: bytes, result: bytes) -> list[dict[str, str]]:
    """The changed 32-bit words, neighbours joined."""
    runs: list[list[int]] = []
    for at in range(0, len(source), 4096):
        if source[at:at + 4096] == result[at:at + 4096]:
            continue
        for word in range(at, min(at + 4096, len(source)), 4):
            if source[word:word + 4] == result[word:word + 4]:
                continue
            if runs and runs[-1][1] == word:
                runs[-1][1] = word + 4
            else:
                runs.append([word, word + 4])
    return [{"offset": hex(start), "bytes": result[start:end].hex()} for start, end in runs]


if __name__ == "__main__":
    if len(sys.argv) != 3:
        raise SystemExit(__doc__)
    library = Path(sys.argv[1]).read_bytes()
    patched = patch(library)
    Path(sys.argv[2]).write_text(json.dumps({
        "source_sha256": hashlib.sha256(library).hexdigest(),
        "result_sha256": hashlib.sha256(patched).hexdigest(),
        "edits": edits(library, patched),
    }, indent=2) + "\n", encoding="utf-8")
    print("written")
