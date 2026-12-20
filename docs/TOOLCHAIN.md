# devkitARM r55 reference

This is the manual SDK recipe adapted from [REGTA-3DSPort-Complete](https://github.com/Epic0522/REGTA-3DSPort-Complete). Skip the bootstrap if you already have the matching compiler, CRT, rules and tools. The port was built with an existing r55 toolchain on macOS. A fresh SDK bootstrap on Linux or macOS remains untested for this port.

Use a dedicated SDK prefix and directories without spaces. Check the downloaded sources against the upstream releases before building. The compiler bootstrap and application build are separate steps.

## 1. Host dependencies and working directories

### Linux (Ubuntu/Debian, x86-64)

```sh
sudo apt-get update
sudo apt-get install build-essential git curl ca-certificates autoconf automake \
  libtool bison flex texinfo pkg-config libgmp-dev libmpfr-dev libmpc-dev \
  zlib1g-dev libncurses-dev libreadline-dev libexpat1-dev \
  xz-utils bzip2 rsync python3 python3-venv ffmpeg
```

Other Linux distributions need the equivalent development packages.

### macOS

Install Xcode Command Line Tools and Homebrew first. The pinned
r55 scripts use Intel-era `/usr/local` include/library paths. The commands
below therefore target an Intel Mac, or an x86-64 shell under Rosetta with a
separate Intel Homebrew on Apple Silicon. Native arm64 SDK bootstrapping is
not covered. Do not mix `/opt/homebrew` arm64 libraries into this build.

```sh
xcode-select --install
```

Wait for installation to finish (skip it if Command Line Tools are already
installed). On Apple Silicon, start a Rosetta shell with `arch -x86_64 /bin/bash`
after installing Rosetta and Intel Homebrew. In that shell, or on an Intel Mac, run the following commands.

```sh
test -x /usr/local/bin/brew
eval "$(/usr/local/bin/brew shellenv)"
brew install autoconf automake libtool bison flex texinfo pkg-config \
  gmp mpfr libmpc xz coreutils rsync python ffmpeg
export PATH="$(brew --prefix bison)/bin:$(brew --prefix flex)/bin:$(brew --prefix texinfo)/bin:$PATH"
export OSXSDKPATH="$(xcrun --show-sdk-path)"
```

Modern macOS SDKs/Clang may need further compatibility patches for these old
sources. This bootstrap route has not been tested on current macOS releases. A Linux x86-64 VM is an alternative for
building both the SDK and the application. Its compiler binaries will not run on macOS.

### Both systems

Use the same shell for the remaining steps.

```sh
export RESA_SDK="$HOME/devkitpro-r55"
export RESA_SDK_SRC="$HOME/resa-sdk-source"
mkdir -p "$RESA_SDK" "$RESA_SDK_SRC/archives"
cd "$RESA_SDK_SRC"
```

## 2. Compiler, Binutils and Newlib

This commit identifies itself as r55 and selects GCC 10.2.0, Binutils 2.34
and Newlib 3.3.0. Do not substitute the `v20201105` tag: that is r54.

```sh
git clone https://github.com/devkitPro/buildscripts.git
git -C buildscripts checkout ef789eddb72421c1b3774767c02ee519cb38fc9e
cd "$RESA_SDK_SRC/archives"
curl -fL --retry 3 -O https://ftp.gnu.org/gnu/gcc/gcc-10.2.0/gcc-10.2.0.tar.xz
curl -fL --retry 3 -O https://ftp.gnu.org/gnu/binutils/binutils-2.34.tar.xz
curl -fL --retry 3 -O https://sourceware.org/pub/newlib/newlib-3.3.0.tar.gz
xz -t gcc-10.2.0.tar.xz binutils-2.34.tar.xz
gzip -t newlib-3.3.0.tar.gz

cd "$RESA_SDK_SRC/buildscripts"
cat > config.sh <<EOF
BUILD_DKPRO_PACKAGE=1
BUILD_DKPRO_INSTALLDIR="$RESA_SDK"
BUILD_DKPRO_SRCDIR="$RESA_SDK_SRC/archives"
BUILD_DKPRO_SKIP_CRTLS=1
BUILD_DKPRO_AUTOMATED=0
export MAKEFLAGS="-j2"
EOF
bash ./build-devkit.sh
```

The scripts apply devkitARM's own patches. Use this compiler for the port.
They reuse the three downloaded archives. Rules and startup objects are skipped
in this step and installed from Git below, avoiding the remaining old-server
downloads. Accept the displayed installation directory. Answer **n** to the
final cleanup question if you want to keep the intermediate files. Do not build
as root. Keep `-j2` on a small VM. Higher parallelism needs more RAM.

## 3. Matching rules and startup objects

The r55 Makefiles use `/opt/devkitpro` inside `DESTDIR`. Stage their output
and copy it into the private SDK rather than overwriting a system installation.

```sh
export DEVKITPRO="$RESA_SDK"
export DEVKITARM="$DEVKITPRO/devkitARM"
export PATH="$DEVKITARM/bin:$DEVKITPRO/tools/bin:$PATH"
cd "$RESA_SDK_SRC"
git clone --branch v1.2.0 --depth 1 https://github.com/devkitPro/devkitarm-rules.git
make -C devkitarm-rules install DESTDIR="$RESA_SDK_SRC/rules-stage"
cp -a "$RESA_SDK_SRC/rules-stage/opt/devkitpro/devkitARM/." "$DEVKITARM/"
git clone --branch v1.0.0 --depth 1 https://github.com/devkitPro/devkitarm-crtls.git
make -C devkitarm-crtls -j2
make -C devkitarm-crtls install DESTDIR="$RESA_SDK_SRC/crtls-stage"
cp -a "$RESA_SDK_SRC/crtls-stage/opt/devkitpro/devkitARM/." "$DEVKITARM/"
```

## 4. Host tools and checks

Build `bin2s`, `3dsxtool` and the Picasso shader assembler for your host OS.

```sh
cd "$RESA_SDK_SRC"
for tool in general-tools 3dstools picasso; do
  git clone "https://github.com/devkitPro/$tool.git" || break
  (
    set -e
    cd "$tool"
    ./autogen.sh
    ./configure --prefix="$DEVKITPRO/tools"
    make -j2
    make install
  ) || break
done
arm-none-eabi-gcc --version
arm-none-eabi-gcc -dumpfullversion
test -f "$DEVKITARM/3ds_rules"
test -f "$DEVKITARM/arm-none-eabi/lib/armv6k/fpu/3dsx_crt0.o"
command -v bin2s picasso 3dsxtool
```

Expect **devkitARM release 55** and **10.2.0**. Repeat the three exports in each new terminal.

Upstream projects include [r55 scripts and patches](https://github.com/devkitPro/buildscripts/tree/ef789eddb72421c1b3774767c02ee519cb38fc9e),
[rules 1.2.0](https://github.com/devkitPro/devkitarm-rules/tree/v1.2.0),
[startup objects 1.0.0](https://github.com/devkitPro/devkitarm-crtls/tree/v1.0.0),
[general-tools](https://github.com/devkitPro/general-tools),
[3dstools](https://github.com/devkitPro/3dstools),
[Picasso](https://github.com/devkitPro/picasso).

Return to the repository root and continue with [the manual build](../BUILD.md#tools). The source tree includes the target libraries. The optional CIA step additionally uses [makerom and ctrtool](https://github.com/3DSGuy/Project_CTR). The checker expects the ctrtool report in English.
