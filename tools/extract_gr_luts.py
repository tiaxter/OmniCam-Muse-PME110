"""Extract the four original RICOH GR LUTs from a firmware that you downloaded yourself.

The files belong to the phone maker: use them on your own phone, do not commit or publish them, nor a
module zip that contains them. Known to work: realme GT8 Pro RMX5200 16.0.0.296 (a zip with
IMAGES/odm.img). An odm.img, sparse or raw, works too.

Needs fsck.erofs (erofs-utils) and, in the output folder, free space for the unpacked odm (about 4 GB,
removed at the end).

Usage: python3 extract_gr_luts.py <firmware.zip | odm.img> <output directory>
Then:  python3 build_pme110_module.py ... --gr-luts <output directory>
"""
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import zipfile
from pathlib import Path

LUTS = ["gr.posi.rgba.bin", "gr.nega.rgba.bin", "gr.bw.rgba.bin", "gr.hi.bw.rgba.bin"]
FOLDER = "/etc/camera/meishe_lut"
SPARSE_MAGIC = 0xED26FF3A
RAW, FILL, SKIP, CRC = 0xCAC1, 0xCAC2, 0xCAC3, 0xCAC4


def read(source, size):
    data = source.read(size)
    if len(data) != size:
        raise SystemExit("the image is truncated: is the download complete?")
    return data


def copy(source, target, size):
    while size:
        data = read(source, min(size, 1 << 22))
        target.write(data)
        size -= len(data)


def unpack(source, target):
    """Writes a sparse or raw Android image as a raw one."""
    head = read(source, 28)
    if struct.unpack_from("<I", head)[0] != SPARSE_MAGIC:
        target.write(head)
        shutil.copyfileobj(source, target, 1 << 22)
        return
    _, _, _, header_size, chunk_header, block, blocks, chunks, _ = struct.unpack("<IHHHHIIII", head)
    read(source, header_size - 28)
    for _ in range(chunks):
        kind, _, count, total = struct.unpack("<HHII", read(source, 12))
        read(source, chunk_header - 12)
        body = total - chunk_header
        if kind == RAW:
            copy(source, target, body)
        elif kind == FILL:
            value = read(source, body)
            if value == b"\0\0\0\0":
                target.seek(count * block, 1)
            else:
                for _ in range(count):
                    target.write(value * (block // 4))
        elif kind == SKIP:
            target.seek(count * block, 1)
        elif kind == CRC:
            read(source, body)
        else:
            raise SystemExit(f"unknown sparse chunk {kind:#x}")
    target.truncate(blocks * block)


def main():
    if len(sys.argv) != 3:
        raise SystemExit(__doc__)
    if not shutil.which("fsck.erofs"):
        raise SystemExit("fsck.erofs not found: install erofs-utils")
    firmware, out = Path(sys.argv[1]), Path(sys.argv[2])
    out.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=out) as temp:
        raw = Path(temp, "odm.raw")
        with open(raw, "wb") as target:
            if zipfile.is_zipfile(firmware):
                with zipfile.ZipFile(firmware) as archive:
                    images = [n for n in archive.namelist() if re.search(r"(^|/)odm\.img$", n)]
                    if not images:
                        raise SystemExit("no odm.img in this zip (payload.bin firmwares must be unpacked first)")
                    with archive.open(images[0]) as source:
                        unpack(source, target)
            else:
                with open(firmware, "rb") as source:
                    unpack(source, target)
        found = Path(temp, "luts")
        run = subprocess.run(["fsck.erofs", f"--extract={found}", f"--path={FOLDER}", str(raw)],
                             capture_output=True, text=True)
        missing = [name for name in LUTS if not (found / name).is_file()]
        if missing:
            raise SystemExit(f"not in this firmware: {', '.join(missing)}\n{run.stderr.strip()}")
        for name in LUTS:
            data = (found / name).read_bytes()
            if not data.startswith(b".MS-LUT "):
                raise SystemExit(f"{name} is not a LUT")
            (out / name).write_bytes(data)
            print(out / name)


if __name__ == "__main__":
    main()
