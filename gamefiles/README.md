# Game files

The 3DSX and CIA share the icon in `banner/sa.smdh`. The CIA embeds
`banner/sa.bnr`, which contains the HOME Menu animation and stereo sound.

Setup copies the four pre-cut WAV files from `resa/disc/AUDIO/MUSIC/`
without changing their sample counts or loop points.

| Track | Intro | Loop |
| --- | --- | --- |
| 'Hold the Line' | `HOLD_FM.WAV` | `HOLD_LOOP.WAV` |
| 'Young Turks' | `YOUNG_FM.WAV` | `YOUNG_LOOP.WAV` |

`bottom_touch.png` provides the touch controls. `manifest.json` lists the
sizes and hashes of the nine runtime overrides. Setup prepares the other
five files from your disc.
