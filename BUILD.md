# Build

## Clone the repository

Install Git and copy the HTTPS URL from the repository's **Code** menu.
Replace `<repository-url>` below with that URL. Choose a path without spaces.

```sh
git clone <repository-url> RESA-3DS
cd RESA-3DS
```

Run the remaining commands from this directory in one POSIX shell.
The checkout includes the target libraries, build scripts, HOME Menu banner,
icon and four final-mission WAV files. Local build output goes under `build/3ds-sa/`.
Keep your disc image outside the checkout.

## Disc

| Check | Expected value |
| --- | --- |
| Release | PS2 PAL SLES-52541 v2.01 |
| ISO size | 4,520,214,528 bytes |
| ISO SHA-256 | `3db84b905dedb72462196d6df5594c72d3ce37fafcaad10f5f51528ce02b7418` |
| Boot file | `SLES_525.41` |
| Boot SHA-256 | `67458503d86d3000546cbccc5a7b2746b4c5172e7c787c24d74424ea01a8a85c` |

Use an unmodified dump of your own disc. The setup script checks the whole ISO before extraction. The translation stage separately identifies the executable. The script edits and hook addresses depend on this exact revision. Store the ISO on a filesystem that supports files over 4 GiB. Only the prepared files go onto the SD card.

```sh
shasum -a 256 "/path/to/your.iso"
```

## Tools

The tested host used macOS, FFmpeg 8.1.1, Python 3.14, Pillow 13, pyelftools 0.33 and an existing devkitARM r55. Linux SDK setup is documented as a reference. Reserve at least 12 GiB of free host space in addition to the ISO and SDK, and 5 GiB free on the card. Allow extra space for an existing installation or a second build profile.

1. Install a POSIX shell, Git, GNU Make, a host C compiler, Python 3.11+ with venv and FFmpeg with libx264 support.
2. Use devkitARM **release 55** with GCC **10.2.0**, matching rules and startup objects. The bundled libctru and Citro3D sources are compiled locally. See [SDK setup](docs/TOOLCHAIN.md) if you do not have the trilogy toolchain.
3. Install the host tools `bin2s`, `picasso` and `3dsxtool` together. CIA builds also need `makerom` and `ctrtool`. Set `MAKEROM` and `CTRTOOL` to absolute executable paths if they are outside PATH.

```sh
export DEVKITPRO=/path/to/devkitpro
export DEVKITARM="$DEVKITPRO/devkitARM"
export TOOLS="$DEVKITPRO/tools/bin"
export PATH="$DEVKITARM/bin:$TOOLS:$PATH"
export JOBS=4
arm-none-eabi-gcc --version
command -v make cc ffmpeg bin2s picasso 3dsxtool
python3 -m venv .venv
. .venv/bin/activate
python3 -m pip install -r requirements.txt
./scripts/verify-layout.sh
```

For a trilogy checkout with an existing local SDK, set `DEVKITPRO` to its `toolchains` directory and `DEVKITARM` to `$DEVKITPRO/devkitARM-r55`. The compiler check rejects different releases. Use simple paths for the repository, SDK and work directory. Disc and card paths may contain spaces when quoted.

## 1. Prepare the game data

```sh
export SA_WORK="$PWD/build/3ds-sa"
./scripts/setup-game.sh "/path/to/your.iso"
```

Use an empty work directory. The script prepares the movies, loading map and control art, adjusts the mission script and particle emitters, converts 11 radio containers and builds their seek tables. It then extracts overlays, runs code analysis and translates the game. Expect several minutes of CPU and disk activity. Translation logs are in `$SA_WORK/logs/`.

Setup prepares **320 files**, including the four final-mission WAVs from
`gamefiles/resa/disc/AUDIO/MUSIC/`. It checks their SHA-256 hashes and copies
them without re-encoding. The game checks all nine overrides at startup.
The installer preserves your existing **Final mission BGM** setting.

## 2. Compile and package

Choose **one** build command. The second produces both formats and checks the CIA using ctrtool.

```sh
./scripts/build.sh
# OR
./scripts/build.sh --cia
```

```sh
./scripts/verify-layout.sh --work
```

| Output under `$SA_WORK` | Purpose |
| --- | --- |
| `out/SA.3dsx` and `out/SA.smdh` | Homebrew Launcher |
| `out/SA.cia` | Optional local HOME Menu installer |
| `runtime/` | Data shared by both launch methods |
| `runtime.json` and `built.json` | Local file hashes |
| `arm-hle/ps2rc-sa.elf` | Intermediate executable |

Both builds use `gamefiles/banner/sa.smdh`. The CIA also includes `gamefiles/banner/sa.bnr` with its original three-second stereo sound.

The generated CIA uses `CTR-P-RESA` and Title ID `00040000002F6300`. Installing it updates an existing title with the same ID. Back up your saves first. The packaging check validates the NCCH identity, icon, banner and New 3DS capabilities. The 3DSX check verifies the embedded SMDH.

## 3. Install and check

Choose the existing `3ds` directory on the SD card. For a rehearsal use an empty local directory named `3ds` outside the checkout.

```sh
./scripts/install-3dsx.sh "/Volumes/SD/3ds"
./scripts/verify-layout.sh "/Volumes/SD/3ds"
```

The installer checks the local files and updates changed entries individually under `resa/`. It skips identical files and leaves saves, settings and unrelated files in place. The optional second argument to `setup-game.sh` stages the data on the card before compilation, as in the trilogy workflow. Running the installer after a build adds the executable and icon.

For audio, check that your console has its DSP firmware at `/3ds/dspfirm.cdc`.

Launch `/3ds/resa/SA.3dsx` through Homebrew Launcher, or install your own `out/SA.cia` on the console using your usual local installer. Both require `/3ds/resa/disc/`, `movies/`, `discmap.txt` and `iso_meta.bin`. The SD check covers the data, 3DSX and icon. It cannot identify the CIA installed on a console.

## Troubleshooting

- **Disc rejected** — check the byte count, region and hash. Repacked and patched images can have the same serial.
- **Interrupted setup** — keep the logs, choose another empty `SA_WORK` and run setup again. Reuse the prepared directory for a compiler or packaging retry. Re-run setup for a different disc revision or translation recipe.
- **Host runs short of RAM** — use `export JOBS=2`. Radio conversion uses three workers independently of the ARM compiler.
- **Missing 3DS rules** — check `DEVKITARM`, `3dsx.specs`, the matching CRT and `TOOLS`. Read [the SDK guide](docs/TOOLCHAIN.md).
- **Content check fails** — reinstall the data and executable from the same work directory. Avoid mixing a different set of movies or music with an older CIA.
- **MVD check fails** — the launch environment must expose the New 3DS hardware service and complete an actual conversion. An emulator or Old 3DS is outside this target.
