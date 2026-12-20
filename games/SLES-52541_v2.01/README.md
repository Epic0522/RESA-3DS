# San Andreas PAL v2.01 game pack

This directory contains the source and metadata for the PlayStation 2 release
identified as SLES-52541 v2.01.

- `src/` and `engine/` adapt the runtime to this game.
- `iop/` and `vu/` provide the audio and vector unit interfaces.
- `convert/` contains the function analysis and translation tools.
- `pack.toml` identifies the supported disc and defines the conversion steps.

The build reads the executable and assets from your own disc image. Generated
C files stay in your local work directory. See the [build guide](../../BUILD.md)
and [third-party notices](NOTICE.md).
