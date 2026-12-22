# Building SourceMod

This document explains how to build SourceMod from source with [AMBuild](https://github.com/alliedmodders/ambuild). Full SourceMod builds are supported on Linux and Windows.

## Requirements

### Common

- Git
- Python 3 with pip
- AMBuild 2.2 or newer
- A compiler with C++20 support, since the build uses `-std=c++20` / `/std:c++20`:
  - Linux: Clang (recommended; this is what CI uses) or GCC
  - Windows: Visual Studio 2019 16.11 or newer, or Visual Studio 2022
- An initialized recursive checkout, since required dependencies are git submodules

### Linux (Debian/Ubuntu)

Install the compiler, 32-bit support, and required libraries:

```sh
sudo dpkg --add-architecture i386
sudo apt-get update
sudo apt-get install -y \
  clang gcc-multilib g++-multilib \
  libc6-dev libc6-dev-i386 lib32stdc++6 lib32z1-dev \
  linux-libc-dev linux-libc-dev:i386 \
  pkg-config libssl-dev libssl-dev:i386 \
  git python3 python3-pip
```

SourceMod's curl extension statically links OpenSSL on Linux. Check the static OpenSSL dependencies reported by `pkg-config`:

```sh
pkg-config --libs --static libcrypto
```

Install the corresponding development packages for both architectures as needed. On OpenSSL 3 distributions, these commonly include libjitterentropy and libzstd (for example, on current Ubuntu: `libjitterentropy3-dev`, `libjitterentropy3-dev:i386`, `libzstd-dev`, and `libzstd-dev:i386`).

If you only build 64-bit binaries (`--targets=x86_64`), the i386 packages and multilib toolchain are not needed. If both GCC and Clang are installed, select Clang explicitly:

```sh
export CC=clang
export CXX=clang++
```

### Arch Linux

Enable the `multilib` repository in `/etc/pacman.conf`, then install the build dependencies:

```sh
sudo pacman -S --needed base-devel git clang python python-pip pkgconf \
  gcc-multilib lib32-glibc lib32-zlib lib32-openssl
```

Also install the packages providing the static libraries reported by `pkg-config --libs --static libcrypto` for each target architecture (for example, zstd and its 32-bit equivalent when using OpenSSL 3).

### Windows

1. Install Git and make sure it is on `PATH`.
2. Install Python 3 and make sure `python` or `py` is on `PATH`.
3. Install Visual Studio 2022, or Visual Studio 2019 16.11 or newer, with the "Desktop development with C++" workload. If using standalone Build Tools, include the MSVC build tools and a Windows 10/11 SDK. The build requires MSVC support for `/std:c++20`.
4. Run commands from a Developer Command Prompt or Developer PowerShell for Visual Studio so the compiler is on `PATH`.

### macOS

Full SourceMod builds are not supported on macOS. Use Linux or Windows.

## Downloading the source and dependencies

Create a working directory and clone SourceMod recursively so submodules such as SourcePawn, AMTL, SafetyHook, hl2sdk-manifests, and curl are present:

```sh
mkdir -p alliedmodders
cd alliedmodders
git clone --recursive https://github.com/alliedmodders/sourcemod
```

If you already have a checkout, update its submodules:

```sh
git submodule update --init --recursive
```

From the `alliedmodders` directory, run the dependency checkout script. It downloads Metamod:Source, the HL2SDK repositories, and MariaDB Connector/C, and installs AMBuild with pip if it is missing:

```sh
bash sourcemod/tools/checkout-deps.sh
```

Use `-s` to limit which SDKs are downloaded and `-m` to skip MariaDB:

```sh
bash sourcemod/tools/checkout-deps.sh -s tf2,css -m
```

The script checks out dependencies next to `sourcemod`, so it should be run from the parent directory, not from inside the SourceMod repository. Do not run it with `sudo`.

On Windows, use the PowerShell script from the parent directory:

```powershell
.\sourcemod\tools\checkout-deps.ps1
.\sourcemod\tools\checkout-deps.ps1 -SDKs tf2,css -NoMariaDB
```

If PowerShell blocks scripts, use:

```powershell
powershell -ExecutionPolicy Bypass -File .\sourcemod\tools\checkout-deps.ps1
```

To install AMBuild manually:

```sh
git clone https://github.com/alliedmodders/ambuild
python3 -m pip install --user ./ambuild
```

## Configuring

Create a build directory and run `configure.py`. By default the build looks for dependencies in the parent directories.

```sh
cd sourcemod
mkdir build
cd build
python3 ../configure.py --enable-optimize --targets=x86,x86_64
```

To build both 32-bit and 64-bit binaries, pass `--targets=x86,x86_64`. Use `--targets=x86_64` for 64-bit only or `--targets=x86` for 32-bit only.

Common options:

- `--enable-optimize`: build optimized release binaries
- `--enable-debug`: build debug binaries with assertions and symbols
- `--targets=...`: comma-separated target architectures (`x86`, `x86_64`)
- `--sdks=...`: comma-separated SDKs to build, or `all`, `present`, or `none`
- `--no-mysql`: disable the MySQL extension
- `--scripting-only`: build only scripting tools and includes
- `--enable-asan`: enable AddressSanitizer (Clang only)
- `--disable-auto-versioning`: disable generated versioning headers
- `--breakpad-dump`: generate/upload Breakpad symbols (release builds)

If dependencies are in non-default locations, pass their paths explicitly:

- `--mms-path=/path/to/mmsource-1.12`
- `--hl2sdk-root=/path/to/sdk/root`
- `--mariadb-path=/path/to/mariadb-connector-c-x86`
- `--mariadb64-path=/path/to/mariadb-connector-c-x86_64`

See `configure.py` for the complete option list.

## Building

From the configured build directory:

```sh
ambuild
```

Or from the SourceMod root, specify the build directory:

```sh
ambuild build
```

The deployable package layout is written to `<build-dir>/package` (for example, `build/package`).

## Troubleshooting

- If configuration cannot find Metamod:Source, ensure `mmsource-1.12` is next to `sourcemod` or pass `--mms-path`.
- If configuration cannot find an HL2SDK, pass `--hl2sdk-root` pointing at the directory containing the `hl2sdk-*` folders.
- If configuration cannot find MariaDB Connector/C, install the dependencies or pass `--no-mysql`.
- If the curl extension fails to load with missing OpenSSL symbols, install the static development libraries reported by `pkg-config --libs --static libcrypto` for each target architecture.
- If submodule files are missing, run `git submodule update --init --recursive`.
