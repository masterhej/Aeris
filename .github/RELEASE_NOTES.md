Aeris is a native, offline viewer for phone authenticator exports. Your phone remains the source of truth.

## Downloads

| Your system | Download |
| --- | --- |
| Windows x64 | `aeris_windows_amd64-setup.exe` (installer) · `aeris_windows_amd64.zip` (portable) |
| Windows ARM64 | `aeris_windows_arm64-setup.exe` (installer) · `aeris_windows_arm64.zip` (portable) |
| macOS 13 or newer (Intel and Apple silicon) | `aeris_macos_universal.dmg` |
| Linux x86-64 · Ubuntu 24.04 or compatible newer systems | `aeris_linux_amd64.AppImage` |
| Linux ARM64 · Ubuntu 24.04 or compatible newer systems | `aeris_linux_arm64.AppImage` |
| Artix / Arch Linux x86-64 | `aeris-1.1.0-1-x86_64.pkg.tar.zst` |

Windows and Mac packages have no publisher signature; the Mac app is not notarized.

## Changes since v1.0.5

- Migrated the entire desktop application from Qt 6 Widgets and QtKeychain to pure C++20 and the **Nuski** (`v0.1.0`) native UI framework (`Nuski::core`, `Nuski::gfx`, `Nuski::window`, `Nuski::gpu`, `Nuski::ui`, `Nuski::desktop`, `Nuski::agent`) — zero Qt or QtKeychain dependencies remain.
- Built in native OS keyring and preference storage directly (Linux Secret Service and KWallet over D-Bus with existing vault/keychain wire compatibility, macOS `Security.framework` / `CFPreferences`, Windows Credential Manager / Registry).
- Replaced Qt resource bundles with a deterministic uncompressed `brands.pak` archive read via `libzip`, plus native Linux `xdg-desktop-portal` file dialogs and ownership-safe secure clipboard wiping.
- Updated Aeris's license to **GPL-3.0-only** alongside Nuski and refreshed third-party notices and SPDX SBOM generation.
- Polished focus modality, framed modal dialogs, keyboard navigation, and About dialog formatting.

## Installation

- **Windows:** run the installer, or extract the portable ZIP and open `bin/aeris.exe`.
- **Mac:** open the DMG and drag Aeris to Applications.
- **Linux AppImage:** `chmod +x aeris_linux_*.AppImage`, then launch it. Without FUSE, use `APPIMAGE_EXTRACT_AND_RUN=1`. A working system keyring is required.
- **Artix / Arch:** `sudo pacman -U ./aeris-1.1.0-1-x86_64.pkg.tar.zst`. Pacman fetches runtime dependencies from the standard repositories. Keep the system fully updated.

Every import replaces the whole Aeris collection after review. Source exports remain untouched. Use **Delete all…** before uninstalling if you want to remove saved accounts and credentials.

Application code is GPL-3.0-only licensed. Bundled runtime dependencies, service artwork, and the demo soundtrack retain their separate licenses; see `THIRD_PARTY_NOTICES.md` and `licenses/`.
