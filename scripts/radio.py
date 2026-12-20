"""Offline original-format 24->18 kHz radio conversion. Never edits live assets."""

import json
import math
import struct
import subprocess
import tempfile
from pathlib import Path

R = Path(__file__).resolve().parents[1]
HEADER = 0x1F84
OLD_BLOCKS = (2048, 2048, 65536, 65536)
NEW_BLOCKS = (2048, 2048, 49152, 49152)


def convert_track(data, work):
    h = bytearray(data[:HEADER])
    desc = [struct.unpack_from("<II", h, 0x1F40 + 8 * i) for i in range(4)]
    assert struct.unpack_from("<H", h, 0x1F80)[0] == 4 and [d[1] for d in desc] == [
        750,
        750,
        24000,
        24000,
    ]
    planes = []
    for i, (size, rate) in enumerate(desc):
        plane = bytearray()
        for off in range(0, size, OLD_BLOCKS[i]):
            at = HEADER + (off // OLD_BLOCKS[i]) * sum(OLD_BLOCKS) + sum(OLD_BLOCKS[:i])
            plane += data[at : at + min(OLD_BLOCKS[i], size - off)]
        assert len(plane) == size
        if i >= 2:
            (work / "source.adpcm").write_bytes(plane)
            subprocess.run(
                [codec, "decode", work / "source.adpcm", work / "source.pcm"],
                check=True,
            )
            subprocess.run(
                [
                    "ffmpeg",
                    "-v",
                    "error",
                    "-nostdin",
                    "-y",
                    "-f",
                    "s16le",
                    "-ar",
                    "24000",
                    "-ac",
                    "1",
                    "-i",
                    str(work / "source.pcm"),
                    "-af",
                    "aresample=18000",
                    "-f",
                    "s16le",
                    str(work / "down.pcm"),
                ],
                check=True,
            )
            subprocess.run(
                [codec, "encode", work / "down.pcm", work / "down.adpcm"], check=True
            )
            plane = (work / "down.adpcm").read_bytes()
            rate = 18000
        planes.append(plane)
        struct.pack_into("<II", h, 0x1F40 + 8 * i, len(plane), rate)
    out = bytearray(h)
    periods = max(math.ceil(len(p) / block) for p, block in zip(planes, NEW_BLOCKS))
    for period in range(periods):
        for p, block in zip(planes, NEW_BLOCKS):
            out += p[period * block : (period + 1) * block].ljust(block, b"\0")
    # Original outer lookup sizes include only the stream payload, not header.
    return bytes(out), len(out) - HEADER


import concurrent.futures
import hashlib
import sys

sys.path.insert(0, str(R))
from ps2rc.convert.disc import open_disc

ISO = sys.argv[1]
WORK = Path(sys.argv[2])
DISC = WORK / "runtime/disc"
codec = WORK / "codec"
subprocess.run(["cc", "-O2", R / "mk/sa_adpcm_codec.c", "-lm", "-o", codec], check=True)
(DISC / "AUDIO/STREAMS").mkdir(parents=True, exist_ok=True)
(WORK / "analysis").mkdir(exist_ok=True)
original = {"radio_containers": "CH CO CR DS HC MH MR NJ RE RG TK".split()}


def digest(p):
    with p.open("rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest()


d = open_disc(ISO)
lookup = bytearray(d.read(d.find("AUDIO/CONFIG/TRAKLKUP.DAT")))
names = d.read(d.find("AUDIO/CONFIG/STRMPAKS.DAT"))
d.close()
records = {name: [] for name in original["radio_containers"]}
for i in range(len(lookup) // 12):
    pak, off, size = struct.unpack_from("<B3xII", lookup, i * 12)
    name = names[pak * 16 : pak * 16 + 16].split(b"\0")[0].decode()
    if name in records:
        records[name].append((i, off, size))


def cook(name):
    d = open_disc(ISO)
    try:
        source = d.read(d.find("AUDIO/STREAMS/" + name + ".PAK"))
    finally:
        d.close()
    target = DISC / "AUDIO/STREAMS" / f"{name}.PAK"
    partial = target.with_suffix(".PAK.partial")
    entries = []
    with (
        tempfile.TemporaryDirectory(prefix="sa-radio-cook-") as tmp,
        partial.open("wb") as out,
    ):
        for tid, off, size in records[name]:
            new, payload = convert_track(source[off : off + HEADER + size], Path(tmp))
            at = out.tell()
            out.write(new)
            entries.append((tid, at, payload))
            assert (
                size % 0x21000 == 0
                and payload % 0x19000 == 0
                and size // 0x21000 == payload // 0x19000
            )
        out.write(bytes((-out.tell()) % 2048))
    # Independent structural/duration checks before replacing this one asset.
    with partial.open("rb") as out:
        for tid, at, size in entries:
            out.seek(at)
            h = out.read(HEADER)
            assert len(h) == HEADER
            assert struct.unpack_from("<H", h, 0x1F80)[0] == 4
            for i in range(4):
                n, rate = struct.unpack_from("<II", h, 0x1F40 + i * 8)
                assert rate == (750 if i < 2 else 18000) and n % 16 == 0
                oldoff = next(v[1] for v in records[name] if v[0] == tid)
                oldn, oldrate = struct.unpack_from(
                    "<II", source, oldoff + 0x1F40 + i * 8
                )
                assert (
                    abs(n * 28 / 16 / rate - oldn * 28 / 16 / oldrate)
                    <= 28 / 18000 + 0.00001
                )
            assert at + HEADER + size <= partial.stat().st_size
    map_entries = []
    for (tid, at, payload), (oldtid, off, size) in zip(entries, records[name]):
        assert tid == oldtid
        map_entries.append(struct.pack("<4I", off, at, HEADER + size, HEADER + payload))
    sidecar = target.with_name(target.name + ".r18")
    map_tmp = sidecar.with_name(sidecar.name + ".partial")
    map_tmp.write_bytes(
        struct.pack(
            "<4s5I", b"R18M", 1, len(source), len(entries), partial.stat().st_size, 0
        )
        + b"".join(map_entries)
    )
    partial.replace(target)
    map_tmp.replace(sidecar)
    result = {
        "name": name,
        "original_bytes": len(source),
        "bytes": target.stat().st_size,
        "sha256": digest(target),
        "entries": entries,
    }
    (WORK / "analysis" / f"radio-18k-{name}.json").write_text(
        json.dumps(result, indent=2) + "\n"
    )
    print(name, len(source), "->", result["bytes"], len(entries), "tracks", flush=True)
    return result


results = []
with concurrent.futures.ThreadPoolExecutor(max_workers=3) as pool:
    for result in pool.map(cook, sorted(records)):
        results.append(result)
