"""Package a local build. Use the bundled RESA icon and HOME Menu banner."""

import os
import shutil
import struct
import subprocess
import tempfile
from pathlib import Path

from assets import HOME_ART, ROOT, check_home_art, sha


def tool(name):
    return os.environ.get(name.upper(), name)


def validate_cia(out):
    with tempfile.TemporaryDirectory(dir=out) as tmp:
        tmp = Path(tmp)

        def inspect(*args):
            proc = subprocess.run(
                [tool("ctrtool"), "--verify", *args],
                stdout=subprocess.PIPE,
                stderr=subprocess.STDOUT,
                text=True,
                check=True,
            )
            for line in proc.stdout.splitlines():
                if "hash:" in line.lower() and "(FAIL)" in line:
                    raise ValueError(line)
            return proc.stdout

        inspect("--contents=" + str(tmp / "content"), out / "SA.cia")
        (content,) = tmp.glob("content.*")
        with content.open("rb") as f:
            header = f.read(512)
        assert header[0x100:0x104] == b"NCCH"
        assert header[0x150:0x160].rstrip(b"\0") == b"CTR-P-RESA"
        assert struct.unpack_from("<Q", header, 0x118)[0] == 0x00040000002F6300
        log = inspect("--exefsdir=" + str(tmp / "exefs"), content)
        for expected in ["mvd:STD", "804MHz", "124MB", "2.44"]:
            assert expected in log, expected
        for name, embedded in [("SA.bnr", "banner.bin"), ("SA.smdh", "icon.bin")]:
            assert sha(out / name) == sha(tmp / "exefs" / embedded)
    print("Checked CIA: CTR-P-RESA / 00040000002F6300, ExeFS and New 3DS settings")


def package(work, tools, cia):
    out = work / "out"
    out.mkdir(exist_ok=True)
    elf = work / "arm-hle/ps2rc-sa.elf"
    binary = elf.read_bytes()
    assert b"sdmc:/3ds/resa/saves" in binary
    assert not any(s in binary for s in [b"saves-qa", b"mission-qa.log", b"SA-QA-1"])
    icon = out / "SA.smdh"
    banner = out / "SA.bnr"
    exe = out / "SA.3dsx"
    check_home_art()
    (out / "SA.cia").unlink(missing_ok=True)
    shutil.copyfile(HOME_ART / "sa.smdh", icon)
    if cia:
        shutil.copyfile(HOME_ART / "sa.bnr", banner)
    subprocess.run([tools / "3dsxtool", elf, exe, "--smdh=" + str(icon)], check=True)
    b = exe.read_bytes()
    assert b[:4] == b"3DSX" and struct.unpack_from("<H", b, 4)[0] >= 40
    off, n = struct.unpack_from("<II", b, 32)
    assert b[off : off + n] == icon.read_bytes() and b[off : off + 4] == b"SMDH"
    if cia:
        subprocess.run(
            [
                tool("makerom"),
                "-f",
                "cia",
                "-o",
                out / "SA.cia",
                "-rsf",
                ROOT / "packaging/sa.rsf",
                "-target",
                "t",
                "-elf",
                elf,
                "-icon",
                icon,
                "-banner",
                banner,
                "-DAPP_TITLE=GTASA For",
                "-DAPP_PRODUCT_CODE=CTR-P-RESA",
                "-DAPP_UNIQUE_ID=0x2F63",
            ],
            check=True,
        )
        validate_cia(out)
    for p in [exe, icon] + ([out / "SA.cia"] if cia else []):
        print(sha(p), p)
