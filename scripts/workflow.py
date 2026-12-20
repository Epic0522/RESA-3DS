"""Local staging for the New 3DS target. No network access or SDK installation."""

import argparse
import json
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

import assets
from assets import ROOT, sha

WORK = Path(os.getenv("SA_WORK", ROOT / "build/3ds-sa")).resolve()
DATA = WORK / "runtime"
RECEIPT = WORK / "runtime.json"
OUT = WORK / "out"
ISO_SHA = "3db84b905dedb72462196d6df5594c72d3ce37fafcaad10f5f51528ce02b7418"
JOBS = str(max(1, int(os.getenv("JOBS", "4"))))


def run(*args):
    subprocess.run(args, check=True, cwd=ROOT)


def require(ok, msg):
    if not ok:
        raise SystemExit(msg)


def check_root():
    require(__debug__ and sys.version_info >= (3, 11), "Use Python 3.11+ without -O")
    require(
        WORK != ROOT
        and WORK not in ROOT.parents
        and (ROOT not in WORK.parents or ROOT / "build" in WORK.parents),
        "Use a separate empty build directory",
    )
    for path in [ROOT, WORK]:
        require(
            not any(c.isspace() or c in "'#:$" for c in str(path)),
            "Use simple checkout and build paths without spaces",
        )
    for name in (
        "gamefiles/manifest.json",
        "gamefiles/bottom_touch.png",
        "packaging/sa.rsf",
        "common/libctru/Makefile",
        "common/citro3d/source/base.c",
        "mk/Makefile.3ds-hle",
        "ps2rc/config.py",
        "games/SLES-52541_v2.01/pack.toml",
        "pytest.ini",
        "hle/3ds/sa_install_check.h",
    ):
        require((ROOT / name).is_file(), "Missing " + name)
    assets.check_music()
    assets.check_home_art()
    print("Source layout, HOME Menu assets and finale music OK", flush=True)


def inventory():
    return {
        p.relative_to(DATA).as_posix(): sha(p)
        for p in sorted(DATA.rglob("*"))
        if p.is_file()
    }


def setup(iso):
    require(
        not WORK.exists() or (WORK.is_dir() and not any(WORK.iterdir())),
        "Set SA_WORK to an empty directory for a new setup.",
    )
    iso = iso.resolve()
    require(
        iso.is_file() and iso.stat().st_size == 4520214528 and sha(iso) == ISO_SHA,
        "Expected the original PAL SLES-52541 v2.01 ISO. See BUILD.md for SHA-256.",
    )
    private = os.getenv("SA_GAMEFILES")
    for t in ("cc", "make", "ffmpeg"):
        require(shutil.which(t), "Missing " + t)
    WORK.mkdir(parents=True, exist_ok=True)
    print("Disc verified. Staging files and preparing art...", flush=True)
    assets.setup(
        iso,
        WORK,
        Path(private).resolve() if private else None,
    )
    run(sys.executable, ROOT / "scripts/radio.py", iso, WORK)
    run(sys.executable, ROOT / "mk/prepare_3ds.py", iso, "--work", WORK, "--jobs", JOBS)
    files = inventory()
    require(
        len(files) == 320,
        "Unexpected number of data files: " + str(len(files)),
    )
    RECEIPT.write_text(json.dumps(files, indent=2) + "\n")
    print("Prepared", len(files), "files in", DATA)


def records():
    require(RECEIPT.is_file(), "Run scripts/setup-game.sh first")
    files = json.loads(RECEIPT.read_text())
    for name, digest in assets.check_music().items():
        require(
            files.get(name) == digest,
            "Outdated finale music. Run setup-game.sh in a fresh SA_WORK directory.",
        )
    return files


def build(cia):
    import package

    verify(DATA, records())
    (WORK / "built.json").unlink(missing_ok=True)
    for var in ("DEVKITARM", "DEVKITPRO"):
        require(os.getenv(var), "Set " + var + " as described in BUILD.md")
    tools = Path(
        os.getenv("TOOLS", Path(os.environ["DEVKITPRO"]) / "tools/bin")
    ).resolve()
    arm = Path(os.environ["DEVKITARM"]).resolve()
    os.environ["TOOLS"] = str(tools)
    os.environ["PATH"] = os.pathsep.join(
        [str(tools), str(arm / "bin"), os.environ["PATH"]]
    )
    version = subprocess.check_output(
        [arm / "bin/arm-none-eabi-gcc", "--version"], text=True
    ).splitlines()[0]
    require(
        "release 55" in version and "10.2.0" in version,
        "Expected devkitARM r55, got " + version,
    )
    print(version, flush=True)
    for name in ("3dsxtool", "picasso", "bin2s"):
        require((tools / name).is_file(), "Missing " + str(tools / name))
    if cia:
        for name in ("makerom", "ctrtool"):
            require(shutil.which(package.tool(name)), "Missing " + name)
    lib = WORK / "libctru"
    shutil.copytree(ROOT / "common/libctru", lib, dirs_exist_ok=True)
    run("make", "-C", lib, "-j" + JOBS, "lib/libctru.a")
    run(sys.executable, ROOT / "mk/prepare_3ds_hle.py", "--work", WORK)
    run(
        "make",
        "-f",
        "mk/Makefile.3ds-hle",
        "game",
        "-j" + JOBS,
        "WORK=" + str(WORK),
        "CTRULIB=" + str(lib),
    )
    package.package(WORK, tools, cia)
    names = ["SA.3dsx", "SA.smdh"] + (["SA.cia"] if cia else [])
    (WORK / "built.json").write_text(
        json.dumps({name: sha(OUT / name) for name in names}, indent=2) + "\n"
    )


def checked_path(root, name):
    path = root / name
    require(
        not Path(name).is_absolute() and ".." not in Path(name).parts,
        "Unsafe file name",
    )
    for parent in (path, *path.parents):
        require(not parent.is_symlink(), "Refusing symlink: " + str(parent))
        if parent == root:
            break
    return path


def verify(root, files):
    for name, digest in files.items():
        path = checked_path(root, name)
        require(
            path.is_file() and sha(path) == digest, "Missing or modified: " + str(path)
        )
    print("Verified", len(files), "files in", root, flush=True)


def destination(parent):
    parent = parent.resolve()
    require(
        parent.is_dir() and parent.name.lower() == "3ds",
        "Specify an existing SD 3ds directory, e.g. /Volumes/SD/3ds",
    )
    target = parent / "resa"
    require(
        not target.is_symlink()
        and WORK not in target.parents
        and target not in WORK.parents
        and target != WORK
        and ROOT not in target.parents,
        "Choose a separate SD location",
    )
    return target


def install(parent, program):
    target = destination(parent)
    files = records()
    verify(DATA, files)
    # Only the exact game-data layout can be updated. Never mirror a whole directory.
    for name in files:
        require(
            (
                name in ("iso_meta.bin", "discmap.txt")
                or name.startswith(("disc/", "movies/"))
            )
            and not any(
                part.lower() in ("saves", "saves-qa") for part in Path(name).parts
            ),
            "Unexpected game data path: " + name,
        )
    sources = [(DATA, files)]
    if program:
        require((WORK / "built.json").is_file(), "Run scripts/build.sh first")
        built = json.loads((WORK / "built.json").read_text())
        binaries = {p: built[p] for p in ("SA.smdh", "SA.3dsx")}
        verify(OUT, binaries)
        sources.append((OUT, binaries))
    updates = 0
    for src, items in sources:
        for name, digest in items.items():
            dst = checked_path(target, name)
            if dst.is_file() and sha(dst) == digest:
                continue
            dst.parent.mkdir(parents=True, exist_ok=True)
            with tempfile.NamedTemporaryFile(dir=dst.parent, delete=False) as temp:
                partial = Path(temp.name)
            try:
                shutil.copyfile(src / name, partial)
                require(sha(partial) == digest, "Copy failed: " + name)
                partial.replace(dst)
                updates += 1
            finally:
                partial.unlink(missing_ok=True)
    print("Updated", updates, "files in", target)


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    commands = cli.add_subparsers(dest="cmd", required=True)
    stage = commands.add_parser(
        "setup-game", help="Prepare one PAL v2.01 disc in an empty work directory"
    )
    stage.add_argument("iso", type=Path)
    stage.add_argument("sd_3ds", nargs="?", type=Path)
    compile_game = commands.add_parser("build", help="Build 3DSX and optionally CIA")
    compile_game.add_argument("--cia", action="store_true")
    copy = commands.add_parser(
        "install-3dsx", help="Install game data and 3DSX without touching saves"
    )
    copy.add_argument("sd_3ds", type=Path)
    check = commands.add_parser(
        "verify-layout", help="Check sources, prepared data or an installed SD tree"
    )
    check.add_argument("sd_3ds", nargs="?", type=Path)
    check.add_argument("--work", action="store_true")
    args = cli.parse_args()
    check_root()
    if args.cmd == "setup-game":
        if args.sd_3ds:
            destination(args.sd_3ds)
        setup(args.iso)
        if args.sd_3ds:
            install(args.sd_3ds, False)
    elif args.cmd == "build":
        build(args.cia)
    elif args.cmd == "install-3dsx":
        install(args.sd_3ds, True)
    elif args.sd_3ds or args.work:
        verify(destination(args.sd_3ds) if args.sd_3ds else DATA, records())
        if (WORK / "built.json").is_file():
            files = json.loads((WORK / "built.json").read_text())
            if args.sd_3ds:
                files.pop("SA.cia", None)
            verify(destination(args.sd_3ds) if args.sd_3ds else OUT, files)


if __name__ == "__main__":
    main()
