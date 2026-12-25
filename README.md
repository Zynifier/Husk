<p align="center">
  <img src="src/app/Husk/Assets.xcassets/AppIcon.appiconset/Icon-Default.png" width="120" height="120" alt="Husk">
</p>

<h1 align="center">Husk</h1>

<p align="center">Android apps and games on your iPhone.</p>

<p align="center">
  <a href="https://itslevii.dev/docs/install">Install</a>
  ·
  <a href="https://itslevii.dev/husk">Compatibility</a>
  ·
  <a href="https://itslevii.dev">Website</a>
  ·
  <a href="https://github.com/Leviidev/Husk/releases">Releases</a>
</p>

<p align="center">
  <a href="https://github.com/Leviidev/Husk/releases"><img src="https://img.shields.io/github/downloads/Leviidev/Husk/total?style=flat-square&color=5B49EB&labelColor=111111" alt="Downloads"></a>
  <a href="LICENSE"><img src="https://img.shields.io/github/license/Leviidev/Husk?style=flat-square&color=5B49EB&labelColor=111111" alt="GPL-2.0-or-later"></a>
</p>

Husk runs Android apps and games on an iPhone. Add an APK, tap it, and it opens
full-screen. It does this three ways:

- **Translation layer** — the game’s own 64-bit Android code runs on the iPhone. Husk stands in for Android around it (C library, Java, GL, Vulkan, audio, input). No Android boot; a game starts in seconds.
- **Emulation** — a full LineageOS guest under QEMU, for apps the translation layer cannot run yet.
- **PS4** — fake packages and game folders on iOS 17.4+.

This repository is the Husk source: the iOS app, the translation layer and QEMU
emulation layer, the build scripts that assemble them into an IPA, and the patches
they apply. It is a fork of upstream [Husk](https://github.com/Leviidev/Husk) that
also carries the **libUE4.so anti-tamper tooling** in
[`patches/libue4-anti-tamper/`](patches/libue4-anti-tamper/), for running protected
Unreal Engine 4 titles under the translation layer (see
[Running a protected UE4 game](#running-a-protected-ue4-game) below).

## Install

Sideload with SideStore, AltStore, or TrollStore. iOS 15.5 or later.

**Guide:** [itslevii.dev/docs/install](https://itslevii.dev/docs/install)

Add this source in SideStore or AltStore (Sources › +). It also lists AetherPS4, Utsuro, Podium and Fathom:

```
https://itslevii.dev/repo.json
```

Or download `Husk.ipa` from [Releases](https://github.com/Leviidev/Husk/releases).

Games need [JIT](https://itslevii.dev/docs/jit), or they can run from [Play without JIT](https://itslevii.dev/docs/play-without-jit) after you import the certificate that installed Husk.

## Screenshots

<table>
  <tr>
    <td align="center"><img src="Screenshots/gta-san-andreas.jpeg" alt="GTA: San Andreas"><br><sub>GTA: San Andreas</sub></td>
    <td align="center"><img src="Screenshots/minecraft-dungeons.jpeg" alt="Minecraft Dungeons"><br><sub>Minecraft Dungeons</sub></td>
  </tr>
  <tr>
    <td align="center" width="33%"><img src="Screenshots/library.png" alt="Library"><br><sub>Library</sub></td>
    <td align="center" width="33%"><img src="Screenshots/game-settings.png" alt="Game Settings"><br><sub>Game Settings</sub></td>
    <td align="center" width="33%"><img src="Screenshots/settings.png" alt="Settings"><br><sub>Settings</sub></td>
  </tr>
</table>

## Building

On a Mac with Xcode, plus `meson`, `ninja`, `pkg-config`, `python3`, `xcodegen`, `qemu-img`, and a Rust toolchain with `aarch64-apple-ios`:

```sh
./scripts/ci_build.sh
```

That produces `build/Husk.ipa`. Later app-only rebuilds: `./scripts/package_ipa.sh` → `~/Desktop/Husk.ipa`.

The PS4 layer is the one piece `ci_build.sh` does not build: `libhuskps4.dylib` is husk-fex's FEXCore plus Bachata-S4's core (branch `husk`), two trees this repository does not vendor. `./scripts/build_ps4_ios.sh` builds it into `build/ios-arm64/lib` from `BACHATA_DIR` and `HUSK_FEX_DIR`, and `package_ipa.sh` refuses to package a bundle without it, so build it first if you want a complete IPA.

### One game as its own app

An Unreal Engine 4 APK can be built as an app that opens straight into the game, with no Husk screen, JIT, or certificate import:

```sh
./scripts/build_angle_ios.sh                          # once
./scripts/build_direct_ipa.sh game.apk "Game Name"    # build/Game Name.ipa
```

The game's libraries are converted on the Mac and embedded as the app's own, so AltStore, SideStore or Xcode signs them with it. The IPA contains the game; do not distribute it.

## Running a protected UE4 game

Some Unreal Engine 4 titles ship `libUE4.so` with a VMProtect-style integrity guard.
When Husk AOT-translates that ELF into an iOS dylib at launch, the guard computes an
unmapped indirect-branch target and the game crashes immediately
(`EXC_BAD_ACCESS` / `CODESIGNING "Invalid Page"`). The tooling in
[`patches/libue4-anti-tamper/`](patches/libue4-anti-tamper/) defeats that guard by
making each lethal function return right after its prologue, before the poisoned
dispatch runs. The patch is six 20-byte windows and leaves the file size unchanged.

Setup (from a copy of the game you own):

1. Install the Python deps the patcher needs:

   ```sh
   pip install capstone numpy
   ```

2. Pull `libUE4.so` out of the APK (`lib/arm64-v8a/libUE4.so`), and get one
   `aot-v10-<hash>-libUE4.so.dylib` that Husk generated from it (any recent one — the
   code layout is stable across hashes). The dylib is used only for analysis; the ELF
   is the real patch target, because Husk re-AOTs it every launch.

3. Produce the patched library:

   ```sh
   python patches/libue4-anti-tamper/patch_libue4_so.py \
       libUE4.so libUE4.patched.so aot-v10-<hash>-libUE4.so.dylib
   ```

   For a different build, derive `--arena` from a crash (`x9` page) and verify `--map`
   against a shared prologue — see
   [`patches/libue4-anti-tamper/README.md`](patches/libue4-anti-tamper/README.md).

4. Swap `libUE4.patched.so` in for the original (repack the APK, or replace the file
   Husk runs on the device) and launch. Use `patches/libue4-anti-tamper/husk_dump.js`
   with Frida if you need to diagnose a fresh crash address.

The patcher edits a copyrighted game binary; keep the input and output on your own
device and do not distribute either.

## Licence

GPL-2.0-or-later. Husk links QEMU (GPLv2), so the shipped binary is a combined GPLv2 work. It cannot go on the App Store. See [docs/01-licensing.md](docs/01-licensing.md).
