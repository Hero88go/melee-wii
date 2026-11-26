# The toolchain

What Melee for the Wii is built with, pinned so that a fork builds the same `melee.dol`. The pins
are in [`wii/toolchain/wii.lock.json`](../toolchain/wii.lock.json).
`python3 wii/tools/setup_toolchain.py` installs from it, and `--check` compares a machine with it.

**Why it matters.** The releases are built with devkitPPC GCC 16.1.0 and libogc 3.1.0. A plain
`pacman -Syu` gets newer versions today: devkitPPC r51 (GCC 16.2.0) and libogc 3.2.1. The port
replaces parts of libogc's SDK and leans on its start-up, so `cmake/Wii.cmake` stops when libogc
is not the lock's. Another GCC still builds, with a warning, but not the released bytes.

## What is pinned

| Part | Pinned to | How it is checked |
| --- | --- | --- |
| devkitPPC, libogc, libfat, zlib, elf2dol, devkitPro's CMake files | devkitPro's own Docker image `devkitpro/devkitppc:20260503` (released the same day as devkitPPC r50 and libogc 3.1.0), pinned by its index digest | Every layer by its digest. Every file by sha256 against `wii/toolchain/devkitpro-wii.<arch>.files` (x86_64 and aarch64) |
| devkitPro's package archives | The same packages' `.pkg.tar.zst` names, URLs and sha256, read from the image's pacman database | sha256, when you install from archives you fetched yourself (`--packages`) |
| CMake, Ninja, Python | Not pinned: CMake 3.25 or newer, any Ninja, Python 3.9 or newer | `--check` reports them |

devkitPro packages pinned (devkitPPC r50):

| Package | Version | Used for |
| --- | --- | --- |
| devkitppc-gcc | 16.1.0-1 | Compiling every object of `melee.dol` |
| devkitppc-binutils | 2.46.0-1 | as, ld, nm, readelf: the link, `wii/tools/hsd_link.py` and `data_layout.py` |
| devkitppc-newlib | 4.6.0.20260123-4 | The C library |
| devkitppc-crtls | 2.0.0-1 | crt0, and `rvl.ld` / `libogc_common.ld`, which `wii/tools/data_layout.py` rewrites |
| libogc | 3.1.0-1 | libogc and its headers |
| libfat-ogc | 2.1.0-4 | `-lfat`: the SD card and USB drive |
| ppc-zlib | 1.3.1-1 | `libz.a`, linked into `melee.dol` |
| gamecube-tools | 1.0.7-1 | elf2dol, which `ogc_create_dol` runs |
| wii-cmake, ogc-cmake, devkitppc-cmake, dkp-cmake-common-utils | 1.0.1-1, 1.3.0-1, 1.1.4-1, 1.5.3-1 | `$DEVKITPRO/cmake/Wii.cmake`, the "wii" preset's toolchain file, and what it includes |
| wii-pkg-config | 0.28-5 | `powerpc-eabi-pkg-config`: devkitPro's `ogc-common.cmake` stops without it |
| wiiload, devkitPPC-gdb (optional) | 0.5.3-1, 14.1-2 (aarch64: 14.1-1) | Sending a DOL to the Homebrew Channel, and gdb against Dolphin. The build uses neither |

devkitARM, the examples and the other portlibs in the image are not installed.

## Installing (Linux and WSL2)

```sh
sudo install -d -o "$USER" /opt/devkitpro-libogc-3.1.0   # once: the "wii" preset's devkitPro
python3 wii/tools/setup_toolchain.py                      # ends "all files match the lock"
python3 wii/tools/setup_toolchain.py --check              # ends "matches the lock"; exit 0
```

The script downloads one 336 MB layer of the image (aarch64: 328 MB) straight from Docker Hub's
registry. Docker, pacman and root are not needed once the folder is yours. The layer is checked
against its digest, and only the build's files are unpacked, each checked against the lock as it
is written. Downloads are cached in `~/.cache/melee-wii-toolchain`. Run again, the script checks
the install and leaves it alone if it matches. A folder it did not make is left alone too when it
matches the lock; if it differs, the script will not replace it unless you pass `--force`.

Another place: `--prefix DIR`. The "wii" preset expects `/opt/devkitpro-libogc-3.1.0`, so
configure that one by hand:

```sh
export DEVKITPRO=DIR DEVKITPPC=DIR/devkitPPC
cmake -S . -B build/wii -G Ninja -DCMAKE_TOOLCHAIN_FILE=$DEVKITPRO/cmake/Wii.cmake
```

`--check` looks at `--root DIR`, else `$DEVKITPRO`, else `/opt/devkitpro-libogc-3.1.0`. It
lists each package with its files ok or differing, and exits 1 when a required one differs.

### Archives instead of the image

devkitPro's package server (pkg.devkitpro.org) refuses scripted downloads, so the default route
uses the image. If you have the archives (downloaded in a browser, or from a pacman cache), pass
the folder:

```sh
python3 wii/tools/setup_toolchain.py --packages ~/Downloads/dkp-r50
```

Each archive must have the name and sha256 listed in the lock (`devkitpro.packages[].archives`).
The installed files are checked against the same file list as the image route, so both routes
give identical trees.

### macOS and Windows without WSL

The script installs Linux programs only. Use devkitPro's own installer with the lock's package
versions, then `--check --root <it>`. Its file lists are Linux builds, so the host programs (gcc,
ld, elf2dol) show as different on macOS, but the libraries, headers and CMake files still compare.

## Updating the lock

1. Choose a newer image tag from Docker Hub (`devkitpro/devkitppc` is tagged by date; the tag
   holds what `pacman -Syu` gave that day). Then run
   `python3 wii/tools/setup_toolchain.py --relock <tag>`. This rewrites the lock's `devkitpro`
   part (digests, layers, package versions and archive sha256 from the image's pacman database)
   and both file lists. To change which packages are locked, edit `WII_PACKAGES` in the script.
2. Install the new lock into a fresh folder (`--prefix ~/devkitpro-new`) and run
   `--check --root ~/devkitpro-new`.
3. Build with it and play it on a Wii: offline, Slippi Online, the launcher, saves on the SD card
   and a USB drive. A new libogc is a change to the port's base.
4. Commit the lock and the two file lists together.

## What is not pinned

- devkitPro's package server refuses scripted downloads (HTTP 403). The archives' sha256 are in
  the lock, but the default install uses the image's layers.
- CMake, Ninja and Python, and the host's C compiler for `wii/tests/host`.
- The decompilation's matching build (`configure.py` downloads its own compilers).
- The Homebrew Channel, IOS and the console's firmware.
- `wii-pkg-config`'s `powerpc-eabi-pkg-config` names `/opt/devkitpro` inside itself. The build
  never runs it: devkitPro's `ogc-common.cmake` only checks that it is there.
- v1.1.1 was built with a devkitPro whose `libz.a`, `elf2dol` and `powerpc-eabi-pkg-config` were
  not the image's (a local zlib 1.3.1 and gamecube-tools build). Its `melee.dol` (sha256
  `3019d78e…`) builds to the byte with the locked ones.
