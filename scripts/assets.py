"""Build private compile-time art and the runtime overrides from a checked disc."""

import hashlib
import json
import shutil
import struct
import subprocess
import sys
from pathlib import Path

import fx
from PIL import Image, ImageFilter

ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT), str(ROOT / "mk")]
from prepare_sa_controls import prepare

from ps2rc.convert.disc import iso_meta, open_disc
from ps2rc.xmb.ps2tex import decode, parse


def sha(file):
    with file.open("rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest()


def patch_script(raw):
    if (
        hashlib.sha256(raw).hexdigest()
        != "4a38e4328c728a32999030b0c1d38aa51217ccdf36154a1c52d0401a13e72340"
    ):
        raise ValueError("Unexpected MAIN.SCM revision")
    data = bytearray(raw)
    # PAL mission table slots 111 and 112 each have a 43-byte prologue.
    b, c = struct.unpack_from("<II", data, 53188 + 24 + 111 * 4)
    b += 43
    c += 43
    # Replace nine attached smoke emitters and reset the three handle counts.
    data[b + 4725 : b + 4725 + 9 * 34] = bytes(9 * 34)
    for offset in (5042, 14227, 18798):
        data[b + offset + 3] = 0
    # Unmute before the chase voice starts, keeping branch offsets unchanged.
    at = c + 41552
    data[at : at + 6] = data[at + 2 : at + 6] + data[at : at + 2]
    return data


def art(disc, out):
    prepare(disc, out / "sa_controls_art.h")
    smoke = next(
        decode(t)
        for t in parse((disc / "MODELS/EFFECTS.TXD").read_bytes())
        if t.name.lower() == "smokeii_3"
    )
    assert smoke.size == (32, 32) and smoke.mode == "RGBA"
    (out / "sa_ceiling_smoke_art.h").write_text(
        "static const unsigned char sa_ceiling_smoke_rgba[4096]={"
        + ",".join(map(str, smoke.tobytes()))
        + "};\n"
    )
    font = next(
        decode(t)
        for t in parse((disc / "MODELS/FONTS.TXD").read_bytes())
        if t.name == "font1"
    )
    cells = []
    for ch in "0123456789$-":
        n = ord(ch) - 32
        x, y = n % 16 * 32, n // 16 * 40
        mask = font.crop((x, y, x + 32, y + 40)).getchannel("A")
        mask = mask.crop(mask.getbbox()).resize(
            (8, 2 if ch == "-" else 11), Image.Resampling.LANCZOS
        )
        ink = Image.new("L", (11, 15))
        ink.paste(mask, (1, (15 - mask.height) // 2))
        rgba = Image.merge(
            "RGBA", (ink, ink, ink, ink.filter(ImageFilter.MaxFilter(3)))
        )
        cells.append("{" + ",".join(map(str, rgba.tobytes())) + "}")
    (out / "sa_cash_art.h").write_text(
        "#define SA_CASH_HEIGHT 15\nstatic const unsigned char sa_cash_glyphs[12][660]={\n"
        + ",\n".join(cells)
        + "};\n"
    )


MUSIC_DIR = "disc/AUDIO/MUSIC/"
MUSIC_FILES = tuple(
    MUSIC_DIR + title + "_" + part + ".WAV"
    for title in ("HOLD", "YOUNG")
    for part in ("FM", "LOOP")
)


HOME_ART = ROOT / "gamefiles/banner"


def check_home_art():
    for name, digest in (
        ("sa.bnr", "7b4094d1c68836c3c6a937a4a33110a0e9e53505791cf806e1a5cb554a683d32"),
        ("sa.smdh", "c904c59e40992b6e72577aaee40d51bf8dbf7ecefb120e20757e293125332d52"),
    ):
        path = HOME_ART / name
        if not path.is_file() or sha(path) != digest:
            raise SystemExit(f"Missing or modified HOME Menu asset: {path.relative_to(ROOT)}")


def check_music():
    """Check the exact distributed edits before doing any disc conversion."""
    refs = json.loads((ROOT / "gamefiles/manifest.json").read_text())["files"]
    entries = {ref["path"]: ref for ref in refs if ref["path"].startswith(MUSIC_DIR)}
    if set(entries) != set(MUSIC_FILES):
        raise SystemExit("Expected four finale music entries in gamefiles/manifest.json")
    for name, entry in entries.items():
        path = ROOT / "gamefiles/resa" / name
        if (not path.is_file() or path.is_symlink()
                or path.stat().st_size != entry["bytes"] or sha(path) != entry["sha256"]):
            raise SystemExit(f"Missing or modified finale music: {path}")
    return {name: entry["sha256"] for name, entry in entries.items()}


def setup(iso, work, private=None):
    base = work / "runtime"
    assets = work / "assets"
    assets.mkdir(exist_ok=True)
    disc = open_disc(str(iso))
    try:
        (base / "disc").mkdir(parents=True, exist_ok=True)
        (base / "discmap.txt").write_text(disc.discmap_text(), encoding="ascii")
        (base / "iso_meta.bin").write_bytes(iso_meta(disc, "synthetic"))
        for item in disc.files:
            name = item.rel
            if name.upper().startswith("MOVIES/") or name.upper() == "AUDIO/PAD":
                continue
            target = base / "disc" / name
            target.resolve().relative_to((base / "disc").resolve())
            if name in ["AUDIO/STREAMS/" + s + ".PAK" for s in STATIONS]:
                continue
            target.parent.mkdir(parents=True, exist_ok=True)
            if name == "DATA/SCRIPT/MAIN.SCM":
                target.write_bytes(patch_script(disc.read(item)))
            elif name == "MODELS/EFFECTS.FXP":
                target.write_bytes(fx.cook(disc.read(item))[0])
            else:
                disc.copy_to(item, str(target))
    finally:
        disc.close()
    art(base / "disc", assets)
    refs = json.loads((ROOT / "gamefiles/manifest.json").read_text())["files"]
    if private:
        for name in ("sa_cash_art.h", "sa_ceiling_smoke_art.h", "sa_controls_art.h"):
            shutil.copyfile(private / "assets" / name, assets / name)
    else:
        subprocess.run(
            [sys.executable, ROOT / "mk/stage_3ds_intro.py", iso, work / "intro"],
            check=True,
        )
    rows = []
    for ref in refs:
        name = ref["path"]
        dest = base / name
        dest.parent.mkdir(exist_ok=True, parents=True)
        if name in MUSIC_FILES:
            # Copy the approved WAV verbatim, including its exact fact sample count.
            shutil.copyfile(ROOT / "gamefiles/resa" / name, dest)
        elif private:
            shutil.copyfile(private / "resa" / name, dest)
        elif name.startswith("movies/"):
            shutil.copyfile(work / "intro" / dest.name, dest)
        digest = sha(dest)
        if (private or name in MUSIC_FILES or name.endswith((".SCM", ".FXP"))) and digest != ref["sha256"]:
            raise ValueError("Override mismatch: " + name)
        if not dest.stat().st_size:
            raise ValueError("Empty override: " + name)
        rows.append(
            ' {"%s",%du,{%s}},'
            % (
                name,
                dest.stat().st_size,
                ",".join("0x%02x" % x for x in bytes.fromhex(digest)),
            )
        )
    (assets / "sa_music_config.h").write_text("#define SA_HAS_FINALE_MUSIC 1\n")
    (assets / "sa_install_manifest.h").write_text(
        "#pragma once\nstruct SaInstallEntry {const char*path;unsigned size;unsigned char sha256[32];};\n"
        "static const SaInstallEntry sa_install_entries[]={\n"
        + "\n".join(rows)
        + "\n};\n"
    )
    print("Install check:", len(rows), "overrides", flush=True)


STATIONS = "CH CO CR DS HC MH MR NJ RE RG TK".split()
