<img src="logo.png" alt="RESA-3DS logo" width="200">

# RESA-3DS

RESA-3DS is REGTA’s port of San Andreas for New Nintendo 3DS, based on PS2RC.

## What changed

- Lower-screen map, HUD and touch controls.
- Nintendo button prompts and a text cheat keyboard.
- ABXY controls for dancing and lowrider challenges.
- Mission titles in the vehicle-name font.
- Smoother map streaming and fewer frame drops in busy scenes.
- Hardware video playback and 18 kHz stereo radio.

## Build and install

Copy the repository URL from **Code → HTTPS** on GitHub.

```sh
git clone <repository-url> RESA-3DS
cd RESA-3DS
```

Set up [devkitARM r55 and the build tools](BUILD.md#tools), then run
the following commands from the repository root.

```sh
./scripts/verify-layout.sh
./scripts/setup-game.sh "/path/to/your.iso"
./scripts/build.sh
./scripts/install-3dsx.sh "/Volumes/SD/3ds"
```

Use `./scripts/build.sh --cia` for a HOME Menu build with the RESA icon,
banner and sound. The 3DSX uses the same icon. Both versions use
`/3ds/resa/` on the SD card. Back up `/3ds/resa/saves/` before updating.

## Controls

| Control | Action |
| --- | --- |
| Circle Pad / C-stick | Move or steer / look around |
| A / B | Sprint or accelerate / jump or brake |
| X / Y | Attack / enter or leave a vehicle |
| D-pad up or down | Change radio stations on release |
| START / SELECT | Pause / cycle camera views |
| A / B in menus | Confirm / back |
| L + R + ZL + ZR | Open the cheat keyboard |

Tap the lower screen to reveal the controls. Lift your finger, then
press L3 or R3, or drag the camera pad.

<img src="gamefiles/bottom_touch.png" alt="L3, R3 and Camera touch controls" width="240">

In *Cesar Vialpando*, use X for up, A for right, B for down and Y for left.
Press both buttons together for diagonals.

<img src="docs/lowrider-cues.png" alt="Diagonal cues: X+A, B+A, B+Y and X+Y" width="480">

## Final-mission music

In *End of the Line*, 'Hold the Line' starts when CJ breaks through the
wall. 'Young Turks' plays during the chase. Both tracks are included and
installed automatically. **Audio → Final mission BGM** defaults to ON.

## Credits

Based on PS2RC by SandstoneDev  
https://github.com/SandstoneDev/PS2RC  
Community: https://discord.gg/wV8x46ZTDu

[License](LICENSE) · [Third-party notices](NOTICE.md) · [Other REGTA ports](https://github.com/Epic0522/REGTA-3DSPort-Complete)
