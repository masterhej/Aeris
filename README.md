<p align="center">
  <img src="assets/icons/aeris-256.png" width="128" height="128" alt="Aeris satin blue A-Shield logo">
</p>

<h1 align="center">Aeris</h1>

<p align="center">
  <strong>Your authenticator codes, at home on your desktop.</strong><br>
  A native, offline viewer for phone authenticator exports.<br>
  Your phone remains the source of truth.
</p>

<p align="center">
  <a href="#build-from-source"><img src="https://img.shields.io/badge/C%2B%2B-20-327bc4?style=flat-square" alt="C++20"></a>
  <a href="#build-from-source"><img src="https://img.shields.io/badge/Nuski-native_UI-41a65c?style=flat-square" alt="Nuski native UI"></a>
  <a href="#your-codes-stay-local"><img src="https://img.shields.io/badge/Offline-by_design-167e9b?style=flat-square" alt="Offline by design"></a>
  <a href="LICENSE"><img src="https://img.shields.io/badge/License-GPL--3.0--only-53657b?style=flat-square" alt="GPL-3.0-only license"></a>
</p>

<p align="center">
  <a href="#quick-start">Quick start</a> ·
  <a href="#formats">Supported formats</a> ·
  <a href="docs/interface.md">Interface</a> ·
  <a href="#build-from-source">Build</a> ·
  <a href="https://github.com/masterhej/Aeris/releases">Releases</a> ·
  <a href="https://github.com/masterhej/Aeris/issues">Issues</a>
</p>

![Aeris in Light theme and Compact layout, with a native titlebar and synthetic user@example.com accounts](docs/screenshots/light-compact.png)

<p align="center"><sub>Light theme · Compact layout · Native Linux titlebar. Captured at 2× display scale; click an image for full resolution. All accounts use user@example.com and synthetic test secrets.</sub></p>

## Find it. Copy it. Get back to work.

Bring an authenticator export to your desktop and keep the code you need within reach. Search by service or account, recognize familiar logos, and copy with a click. Aeris works offline, with an encrypted collection protected by your operating system's keyring.

| At your fingertips | In Aeris |
| --- | --- |
| Fast code access | Search accounts, click to copy, or use Enter and Ctrl/Cmd+C |
| Familiar services | 2,964 bundled service logos, with colored badges for unknown issuers |
| Your preferred order | Drag and drop accounts; order persists across restarts |
| Room to breathe | List, Compact, and responsive Cards layouts |
| A comfortable desktop | Nine appearance choices, from Midnight and Ocean to Paper |
| Clear feedback | Live countdowns, an inline copied checkmark, and clipboard clearing after 30 seconds |
| Local storage | One encrypted collection secured by the system keyring; source exports remain untouched |

## Video demo

[Watch the 14-second demo](docs/media/aeris-demo-14s.mp4): the offline viewer, encrypted local collection, and native code-copying interface.

[Video provenance and music license](docs/media/aeris-demo-14s.md).

## Download

**[Aeris v1.0.5](https://github.com/masterhej/Aeris/releases/tag/v1.0.5)** provides **Artix/Arch x86-64 pacman**, **Linux x86-64 and ARM64 AppImage**, **Windows x64 and ARM64 installer/portable ZIP**, and **universal macOS DMG** packages, with [checksums](https://github.com/masterhej/Aeris/releases/download/v1.0.5/SHA256SUMS), SPDX SBOMs and a source archive.

**Artix / Arch Linux:** [download the native package](https://github.com/masterhej/Aeris/releases/download/v1.0.5/aeris-1.0.5-1-x86_64.pkg.tar.zst), then install it:

```sh
sudo pacman -U ./aeris-1.0.5-1-x86_64.pkg.tar.zst
```

Pacman installs any missing runtime libraries from the standard repositories. No compilation, build tools, AUR helper, or AppImage is required. Your existing KWallet can store Aeris credentials. Keep the system fully updated. It is a release download, not a package in the official repositories.

[Download the Linux AppImage →](https://github.com/masterhej/Aeris/releases/download/v1.0.5/aeris_linux_amd64.AppImage) ([ARM64](https://github.com/masterhej/Aeris/releases/download/v1.0.5/aeris_linux_arm64.AppImage))

Make it executable with `chmod +x aeris_linux_amd64.AppImage`, then open it. If FUSE is unavailable, run `APPIMAGE_EXTRACT_AND_RUN=1 ./aeris_linux_amd64.AppImage`. The baseline is Ubuntu 24.04 or compatible newer Linux systems; a working system keyring is required. Windows users can download the [x64 installer](https://github.com/masterhej/Aeris/releases/download/v1.0.5/aeris_windows_amd64-setup.exe) or [portable ZIP](https://github.com/masterhej/Aeris/releases/download/v1.0.5/aeris_windows_amd64.zip) (also for [ARM64](https://github.com/masterhej/Aeris/releases/download/v1.0.5/aeris_windows_arm64-setup.exe)) and launch `bin/aeris.exe` from the extracted ZIP. Mac users can download the [universal DMG](https://github.com/masterhej/Aeris/releases/download/v1.0.5/aeris_macos_universal.dmg) for macOS 13 or newer. The Windows and Mac packages have no publisher signature, and the Mac package is not notarized.

## Quick start

1. **Open Aeris.** Unlock your system keyring if prompted.
2. **Import your export.** Choose **Import…** or drop export files onto the window. Select all parts of a Google multipart export together.
3. **Review and confirm.** Check the account count and any excluded token types. Each import replaces the entire Aeris collection.
4. **Copy a code.** Search by issuer or account, then click a row or press Enter. Drag accounts to arrange them in your preferred order.

Use the layout buttons or **Ctrl/Cmd+1–3** to switch views. The **Theme** menu remembers your appearance choice. Clipboard clearing leaves content copied by another application alone.

## Make it feel like your desktop

Choose System, Light, Dark, Midnight, Ocean, Forest, Violet, Rose, or Paper. All three layouts share the same accounts, service logos, countdowns, and copy feedback.

<table>
  <tr><th width="50%">Dark · Cards</th><th width="50%">Ocean · Cards</th></tr>
  <tr>
    <td><a href="docs/screenshots/dark-cards.png"><img src="docs/screenshots/dark-cards.png" alt="Aeris Dark theme in Cards layout with native titlebar and synthetic user@example.com accounts"></a></td>
    <td><a href="docs/screenshots/ocean-cards.png"><img src="docs/screenshots/ocean-cards.png" alt="Aeris Ocean theme in Cards layout with native titlebar and synthetic user@example.com accounts"></a></td>
  </tr>
  <tr><th width="50%">Violet · Cards</th><th width="50%">Forest · Compact</th></tr>
  <tr>
    <td><a href="docs/screenshots/violet-cards.png"><img src="docs/screenshots/violet-cards.png" alt="Aeris Violet theme in Cards layout with native titlebar and synthetic user@example.com accounts"></a></td>
    <td><a href="docs/screenshots/forest-compact.png"><img src="docs/screenshots/forest-compact.png" alt="Aeris Forest theme in Compact layout with native titlebar and synthetic user@example.com accounts"></a></td>
  </tr>
  <tr><th width="50%">Paper · Compact</th><th width="50%">Rose · List</th></tr>
  <tr>
    <td><a href="docs/screenshots/paper-compact.png"><img src="docs/screenshots/paper-compact.png" alt="Aeris Paper theme in Compact layout with native titlebar and synthetic user@example.com accounts"></a></td>
    <td><a href="docs/screenshots/rose-list.png"><img src="docs/screenshots/rose-list.png" alt="Aeris Rose theme in List layout with native titlebar and synthetic user@example.com accounts"></a></td>
  </tr>
  <tr><th width="50%">Midnight · List</th><th width="50%">System · List</th></tr>
  <tr>
    <td><a href="docs/screenshots/midnight-list.png"><img src="docs/screenshots/midnight-list.png" alt="Aeris Midnight theme in List layout with native titlebar and synthetic user@example.com accounts"></a></td>
    <td><a href="docs/screenshots/system-list.png"><img src="docs/screenshots/system-list.png" alt="Aeris System theme in List layout with native titlebar and synthetic user@example.com accounts"></a></td>
  </tr>
</table>

[Explore the interface →](docs/interface.md)

## Your codes stay local

Aeris reads exports from your phone authenticator and stores one encrypted snapshot. It does not synchronize changes back to your phone. Service artwork ships with the application and needs no network requests.

A working Secret Service or KWallet is required on Linux; there is no plaintext key fallback. **Delete all…** removes Aeris's imported snapshot and saved credentials after confirmation. Your original export files are never modified. Closing the window exits the app; an active save finishes before closing.

[Storage design and recovery →](docs/architecture.md)

## Formats

| Source | Exports |
| --- | --- |
| Aegis | Plain and password-encrypted JSON |
| Google Authenticator | Migration links in text files; PNG/JPEG migration screenshots; complete multipart batches |
| Raivo OTP | JSON and password-protected ZIP |
| 2FAS | Plain and password-encrypted `.2fas`, schemas 1–4 |
| Ente Auth | Plain OTP-link text and password-encrypted exports |
| Bitwarden Authenticator | Android/iOS JSON and CSV |
| Proton Authenticator | Plain and password-encrypted JSON v1 |
| andOTP | Plain JSON; current and legacy password-encrypted backups |
| Other authenticators | Text files containing `otpauth://` export links |

TOTP supports SHA-1, SHA-256 and SHA-512, 1–10 digits, and source periods of 1–86400 seconds. Steam codes are supported. HOTP and other token types are named in the exclusion review; importing a supported subset requires confirmation. Failed passwords, invalid supported entries, unknown versions, incomplete Google batches and empty imports keep the existing collection.

Select every file in a Google multipart export together. Ordinary enrollment QR images, password-manager vaults, service-connected cloud backups and PGP-encrypted andOTP exports are outside this release. See [format details and upstream references](docs/formats.md) for limits and known export quirks.

## Build from source

C++20, CMake 3.24+, Ninja, Python 3, Nuski, OpenSSL 3, libsodium, libzip and ZXing-C++ 2.2+ are required. There is no Qt or QtKeychain dependency: Aeris is a pure C++20 application built on the Nuski native UI framework, with native OS keyring support built in. Python 3 runs the asset generators (`scripts/pack-brands.py` for the deterministic `brands.pak` archive and `scripts/embed-assets.py` for embedded core resources).

Nuski is discovered in this order: an installed `Nuski` CMake package, the `NUSKI_SOURCE_DIR` cache variable, a sibling `../nuski` checkout, or a pinned FetchContent download.

Ubuntu 24.04:

```sh
sudo apt install cmake ninja-build pkg-config g++ python3 \
  libssl-dev libsodium-dev libzip-dev libzxing-dev
git clone https://github.com/cyberfracture/nuski.git ../nuski   # or pass -DNUSKI_SOURCE_DIR=...
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure
./build/aeris
```

On Arch/Artix, the library packages are `openssl libsodium libzip zxing-cpp` plus a `python` interpreter. A working Secret Service or KWallet is required to save or reopen imported accounts; there is no plaintext key fallback. Unlock the keyring and select **Retry** if unavailable.

For local Windows x64 and Intel macOS packages using verified BuildLab builders:

```sh
python3 scripts/build-local.py --target all
```

The driver builds, tests and packages each native target, then collects verified
outputs under `release-assets/`. [Release instructions](docs/releases.md) describe
the lab path, caches, individual targets and acceptance checks, along with the
existing Linux packaging and universal macOS helpers. Packages are unsigned by a
publisher. See the release page for published packages.

## Documentation and development

| Guide | Covers |
| --- | --- |
| [Interface](docs/interface.md) | Layouts, themes, service logos, copying, and account order |
| [Import formats](docs/formats.md) | Supported exports, limits, and upstream references |
| [Architecture](docs/architecture.md) | Models, encrypted storage, keyring ownership, and recovery |
| [Verification](docs/verification.md) | Tests, measured results, and platform acceptance |
| [Releases and packaging](docs/releases.md) | Dependencies, AppImages, installers, archives, and release checks |
| [Application artwork](docs/branding.md) | The A-Shield master and platform icon generation |

Tests use synthetic secrets only. Regenerate fixtures with `python scripts/fixtures.py` after installing `scripts/requirements.txt` in a virtual environment. `scripts/lint.py` enforces Lizard 1.17.31 cyclomatic complexity ≤10 and clang-tidy cognitive complexity ≤15 for maintained C++ functions. The optional CI workflow includes ASan/UBSan and libFuzzer. GitHub Actions are disabled to conserve quota; workflows must only be enabled and run on explicit request.

## License

**GPL-3.0-only** · © 2026 Aleksandr Oreshkin · CYBER FRACTURE

See [LICENSE](LICENSE) and [third-party notices](THIRD_PARTY_NOTICES.md). Bundled service logos and the [demo soundtrack](docs/media/aeris-demo-14s.md) retain their respective licenses and owners' rights.

<p align="center">
  <a href="https://cyberfracture.com">CYBER FRACTURE</a> ·
  <a href="https://github.com/masterhej/Aeris">Source</a> ·
  <a href="https://github.com/masterhej/Aeris/releases">Releases</a>
</p>
