# Verification record

**Architecture note:** Aeris is now a pure C++20 application built on the Nuski native UI framework, with native OS keyring support (Linux Secret Service/KWallet over `nuski::core::dbus`, macOS Security.framework, Windows credential manager) and no Qt or QtKeychain dependency. Brand artwork ships in the deterministic `brands.pak` archive and the application is GPL-3.0-only. The dated sections below are historical records: entries for v0.1.0 through v1.0.5 describe verification of the former Qt 6 / QtKeychain implementation exactly as performed at that time (including references to Qt platform plugins, Qt SDK versions and Qt-specific deployment tooling); they are retained for provenance and do not describe the current Nuski build. Current build and verification procedures are the Nuski-based ones described in this note, the Reproduce section, `docs/releases.md` and the README.

Current verification procedure: configure with CMake 3.24+ and Ninja against a C++20 toolchain with Nuski resolved (installed `Nuski` package, `NUSKI_SOURCE_DIR`, sibling `../nuski` checkout or pinned FetchContent), OpenSSL 3, libsodium, libzip, ZXing-C++ 2.2+ and Python 3; run the CTest suites, the complexity gates, the keyring probe and packaged smoke launches on each target platform before publication.

Local verification completed on 2026-10-06 for Aeris 0.1.0. This is a Linux preflight, not a claim that the unrun release matrix has passed.

## Executed checks

- Release builds on the Artix host (Clang 23, Qt 6.11.2) and Ubuntu 24.04 container (Clang 18, Qt 6.4.2). Both pass all five CTest suites: core, imports, storage, UI and unavailable keyring.
- 77 synthetic import fixture cases cover every advertised plain/encrypted adapter, all four 2FAS schemas, wrong passwords, Unicode, corruption, unsupported tokens, unknown versions, empty inputs and Google multipart/PNG/JPEG exports. Additional tests exercise workload bounds, negative numeric fields, password/format prompts and source-file preservation.
- RFC 6238 vectors for all three hashes; independently calculated Steam reference codes; rollover, custom periods, forward/backward clock changes and copying across an expiry boundary.
- Replacement, journal/write/keyring failures, staged-key recovery, failed old-key retirement, interrupted deletion, deletion during pending cleanup, corrupt ciphertext and removal of abandoned encrypted staging files. Tests scan persisted files for synthetic secrets and account names, and verify complete removal after deletion. Source review found no secret/account/password logging in application code.
- A real desktop QtKeychain write/read/delete round trip succeeded using a new random test credential. The unavailable-keyring test uses an invalid session-bus address and confirms rejection with insecure fallback disabled.
- UI tests exercise search, Enter and Ctrl/Cmd+C, clipboard ownership including identical replacement text, 30-second expiry, malformed drag-and-drop, replacement cancellation, explicit HOTP exclusions and complete deletion. Light/dark palettes, long names, empty state and About were rendered and visually reviewed at 1× and 2× scale.
- Lizard **1.17.31** passes cyclomatic complexity ≤10 for maintained C++ functions. clang-tidy passes cognitive complexity ≤15. Generated protobuf and dependencies are excluded; Qt assertion macro expansions are ignored, with no blanket function suppressions.
- Ubuntu Clang 18 **ASan + UBSan** passes all five suites. The final 60-second libFuzzer parser campaign completed 59,748 inputs without a crash (61 seconds including shutdown). Fuzzing uses a 64 KiB input limit and a 2 GiB RSS ceiling; unit tests cover encrypted/KDF paths separately.
- The amd64 AppImage passes packaged startup on X11 (Xvfb) and Wayland (headless Weston), with bundled platform and Wayland integration plugins. Headless Mesa reports unavailable GPU acceleration and uses software rendering. The package has a validated SPDX SBOM and bundled dependency notices.
- actionlint 1.7.7 validates both workflows; Python scripts compile and shell packaging scripts pass Bash syntax checks.

The host's bleeding-edge system Qt/protobuf libraries were unsuitable for mixed instrumented/noninstrumented sanitizer builds (protobuf layout mismatch and an allocation mismatch inside system Qt). Sanitizer acceptance therefore uses the clean Ubuntu 24.04/Clang 18 dependency baseline used by CI. No sanitizer suppressions were added to hide those failures.

## Linux reference measurements

AMD Ryzen 7 5800H, x86_64 Artix Linux, kernel 7.2.7-zen1-1-zen, glibc 2.44, Clang 23 Release build, Qt 6.11.2. `scripts/benchmark.py --build build-release` uses Qt's offscreen platform and an isolated application-data directory. The first startup is discarded. CPU is process user+system time over a five-second idle interval, relative to one CPU core.

| Measurement | Observed |
| --- | --- |
| Warm empty startup, five runs | 147, 165, 141, 150, 155 ms |
| Load/show encrypted 1,000-account session | 135 ms |
| Filter 1,000 accounts | 0.616 ms |
| Idle CPU, 1,000 accounts | 0.4% |
| Normal session RSS, 1,000 accounts | 70,444 KiB (68.8 MiB) |
| Host executable, excluding shared dependencies | 533,744 bytes |
| Ubuntu amd64 AppImage, bundled runtime | 30,468,600 bytes (29.1 MiB) |
| Encrypted Ente fixture, Argon2id 64 MiB / 2 passes | 136 ms process wall time; 89,268 KiB peak process RSS |

The 1,000-account benchmark uses an in-memory credential backend with a real encrypted snapshot; system-keyring latency is excluded. The Ente peak was measured separately using child-process resource usage. A supported 1 GiB Ente KDF can consume much more memory. These are reference observations, not guarantees for every compositor, keyring or machine. Raw local results are in `build-release/benchmark.json` and `build-release/encrypted-import-measurement.json`.

## Reproduce

```sh
cmake -S . -B build-release -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=clang++
cmake --build build-release --parallel 3
ctest --test-dir build-release --output-on-failure
.venv/bin/python scripts/lint.py --build build-release
python scripts/benchmark.py --build build-release
./build-release/keychain_probe
```

For sanitizer/fuzzer reproduction, use Ubuntu 24.04 and the exact commands in `.github/workflows/ci.yml`. The fixture generator dependencies are pinned in `scripts/requirements.txt`. `AERIS_QA_DIR` saves UI snapshots when running `test_ui`; the high-DPI pass renders at 2× display scale. With the Nuski migration, configure must resolve Nuski (installed package, `-DNUSKI_SOURCE_DIR=...`, sibling `../nuski` checkout or pinned FetchContent) before building; there is no Qt or QtKeychain prerequisite.

## File chooser freeze regression

A desktop trial exposed a freeze that startup-only package smoke tests missed. With the Ubuntu Qt 6.4.2 runtime on the newer KDE/Wayland host, opening the fallback file chooser spun in `QMimeDatabase::mimeTypeForFile` while obtaining file icons. A standalone chooser reproduced the same stack. Using generic file/folder icons avoided that lookup and the diagnostic chooser opened and closed normally.

The import chooser now supplies generic icons for the Qt fallback, while leaving native platform dialogs enabled. `UiTest::filePicker` opens the actual import chooser, waits for directory entries and multiple timer heartbeats, cancels it, and checks that the collection is unchanged. The test passes on the KDE/Wayland host with the bundled Qt 6.4.2 libraries (730 ms including test setup/cleanup). Release and sanitizer suites and complexity gates also pass. The earlier startup smoke tests alone did not cover this interaction.

## Interface refinement verification

The follow-up interface pass adds complete themes, thin controls, List/Compact/Cards layouts, offline account badges and transient in-place copy feedback. Tests cover all **27 theme/layout combinations**, readable search foreground/background contrast, malformed system palette recovery, saved appearance, repeatable/distinct account identities, card columns and minimum-width resizing. Copy feedback is checked for mouse and keyboard activation, including the native Wayland focus timing case. Screenshots were reviewed at 1× and 2× scale with synthetic accounts; see `docs/interface.md`.

All five release and ASan/UBSan suites pass after these changes; Lizard 1.17.31 and clang-tidy complexity gates pass. The Qt 6.4.2 packaged runtime also passes the System-theme presentation, Import chooser and copy-animation checks on the KDE/Wayland host. X11 and Wayland packaged startup smoke tests pass. Import/cryptographic behavior is unchanged; the earlier parser fuzz results remain the parser verification record.

A repeat of the same reference benchmark observed warm startup **122, 123, 117, 129, 116 ms**, 1,000-account load/show **138 ms**, filtering **0.401 ms**, idle CPU **0.2%**, and normal session RSS **72,240 KiB**. Raw results are in `build-release/benchmark-ui.json`; the original baseline table above remains as the initial measurement record.

## Remaining release acceptance

Windows x64 installer/ZIP and Intel macOS DMG/app-archive packages now pass local native tests, real system-keychain/vault checks and packaged launches through BuildLab, as recorded below. The Linux arm64 AppImage, Windows arm64 installer/ZIP and universal macOS DMG have **not been built or executed locally**. Each additional architecture needs native build, test, deployment and packaged acceptance before publication. Publisher signing and macOS notarization also remain pending. GitHub Actions are disabled; local acceptance does not require a workflow dispatch. The accepted Windows and Intel Mac packages were subsequently added to the existing v0.1.0 release at the user's request.

Synthetic compatibility tests are comprehensive for the implemented layouts, but do not replace user trials with current phone applications. Parser fuzzing is time-bounded and is not a security audit. OS swap, crash dumps and external clipboard managers are outside Aeris's memory/clipboard ownership guarantees; see the architecture document.

## About text layout

The About dialog reflows the bundled legal documents as Markdown paragraphs instead of double-wrapping their source line breaks. Separate MIT license and Dependencies tabs use a wider, resizable reading area. The regression test checks paragraph continuity, both documents' final text, horizontal overflow and scrolling to the end of the license. Tests passed on Qt 6.4.2 and 6.11.2, including 2× scaling; the rendered dialog was visually reviewed.

## Offline service logos

The service-logo pass bundles and validates all **2,949 standard PNGs** from
selfh.st/icons revision `2053b70b283ffed5f2cc1424d1e17d9c554a846d`. Every resource
is decoded with Qt and checked against its catalog SHA-256, alpha channel and
128×128 size bound. The catalog also records original PNG and upstream archive
checksums. The regeneration script rejects an archive with the wrong checksum.
The collection's CC-BY-4.0 attribution/license accompanies the MIT application
and is represented in the packaged SBOM.

Host Qt 6.11.2 and Ubuntu Qt 6.4.2 Release builds pass all five CTest suites;
the Ubuntu ASan/UBSan build also passes all five. The UI suite now includes
normalization, explicit aliases, permanent ambiguity rejection, misleading
partial names, unknown services, email non-inference, Steam override, duplicate
accounts, image decoding, cache size/scale keys and eviction at the 8 MiB
pixel budget. Pixel comparisons verify that missing and unreadable resources
paint exactly the existing badge. Lizard and clang-tidy complexity gates pass.

All 27 theme/layout combinations were rendered and visually reviewed at 1× and
2× scaling, including selected rows and copy feedback. Logos, original colors,
neutral backing and account accents remain legible. Updated screenshots are in
`docs/screenshots`; the full QA renders are in `build-release/qa-brands-1x` and
`build-release/qa-brands-2x`. The final high-DPI presentation/image/cache/copy
subset passes 32 checks.

The final benchmark measured **0.531 ms** to filter 1,000 accounts (under the
50 ms gate), **179 ms** for encrypted 1,000-account load/show, **0.2%** idle CPU,
and **73,760 KiB** RSS. Warm empty startup measured 151, 133, 141, 146 and 150 ms.
The full results are in `release-assets/linux-brand-icons-benchmark.json`.
These measurements ran on the same host as the earlier reference observations.

The rebuilt Linux amd64 AppImage is **60,336,632 bytes** and passes X11/Xvfb and
Wayland/Weston smoke tests. Its validated SBOM, bundled notices, source archive,
source manifest and release checksums have been refreshed. The workspace has no
Git metadata, so the source archive and manifest capture the exact local source;
no Git commit or remote publication was possible. Other-platform acceptance
remains as listed above. Token entries, imports and encrypted storage are unchanged.

## Additional issuer coverage

The follow-up adds **15 supplemental logos**, bringing the bundle to **2,964**,
and exact aliases for all 20 reported issuer strings: wordpress.org, monogodb,
wordpress.com, godaddy, patelco, fidelity, gog, chase, dreamhost,
rocket-mortgage, rocket-money, spaceship.com, zoho, intuit, rockstar, ubisoft,
tastyworks, mysonicwall, id.me and dwservice.net. The misspelling monogodb is an
explicit MongoDB alias; tastyworks maps to tastytrade artwork. GOG/Gogs and
Zoho/Zoho Mail remain separate. No substring, arbitrary-domain or account-email
matching was introduced.

Forty data-driven cases cover those strings and common service/domain aliases,
including cached model roles, case normalization, misleading suffixes, email
non-inference and image loading at 1×/2×. All 2,964 bundled PNGs pass catalog
checksum, decoding, alpha and dimension validation. The host and Ubuntu Release
builds pass all five CTest suites, including **88 UI checks**. The high-DPI
issuer/asset/filtering subset passes **44 checks**. Filtering 1,000 accounts
measured **0.545 ms** in the full host suite and **0.620 ms** in the 2× subset.
Lizard and clang-tidy pass. The artwork contact sheet was visually reviewed.
The application matching/rendering implementation was unchanged; this pass adds
artwork, aliases, regression coverage and offline preparation support.

Original supplemental files, source URLs/revisions and SHA-256 values are retained
in `assets/brand-sources`. Their ownership/attribution is recorded separately
from the MIT application and CC-BY-4.0 base collection. Offline regeneration is
byte-for-byte idempotent. The Linux amd64 AppImage, notices, SBOM, source archive,
source manifest and release checksums were refreshed for this coverage update;
packaged X11/Xvfb and Wayland/Weston startup smoke tests pass.

## Drag-and-drop account order

Accounts can be moved in List, Compact and Cards by dragging to an insertion
marker. Search remains active; destinations map to visible neighbors while
hidden accounts retain their relative order. Escape, release outside the view,
and no-op moves do not save or copy a code. Autoscroll runs only during a drag.
A successful save preserves the moved account's selection and keyboard focus.

A new `order` suite adds **18 checks** covering model move notifications,
persistent indexes and cached identities, duplicate labels with distinct
secrets, upward/downward moves, all layouts, filtered moves and hidden tails,
reopening the encrypted collection, clipboard preservation, cancellation,
no-op write suppression, edge scrolling, failed snapshot/journal/keyring writes,
subsequent successful retries, and committed saves with credential-cleanup
warnings. Failed saves leave the displayed order intact. The existing vault
array and transactional replacement path are used without a schema change.

All **six CTest suites** pass on the host Release build (Qt 6.11.2), Ubuntu
Release build (Qt 6.4.2), and Ubuntu ASan/UBSan build. The complete order suite
also passes at 2× scaling and on X11/Xvfb with Qt 6.4.2. The native test harness
explicitly activates its window before checking keyboard focus. Insertion
markers were visually reviewed in all three layouts at 1× and 2×. Lizard and
clang-tidy complexity gates pass. Existing import, clipboard and brand-image
regression tests remain passing.

The Linux amd64 AppImage was rebuilt and passed X11/Xvfb and Wayland/Weston
startup smoke tests. Because the prior AppImage was in use, the replacement was
built and tested in a staging directory, then installed by atomic rename without
stopping the running application. Restarting loads the new version. The SBOM,
source archive, manifest, checksums, interface documentation and local provenance
were refreshed for this change. Other-platform native acceptance remains pending.

## Order-save freeze correction

The worker-based keyring probe reproduced a stalled follow-up request with the
AppImage's Qt 6.4.2 / QtKeychain 0.14.2 libraries. The older probe ran every job on
the main thread and did not cover the application's changing worker threads.
QtKeychain jobs now live on the application event loop, with queued completion
back to their caller. Real-keyring tests now include write/read/delete on fresh
workers and repeated encrypted synthetic-vault import/load/reorder/delete.
These pass with both the host and bundled libraries; no real account collection
was used or modified by the tests.

The order suite now has **19 checks**. A deliberately blocked keyring write
verifies continued search and copying, prevention of overlapping reorders,
correct persisted order after completion, and deferred close without blocking
the event loop. All six suites pass in host Release, Ubuntu Release and Ubuntu
ASan/UBSan builds. The order suite also passes at 2× scaling and X11/Xvfb.
The rebuilt AppImage passes X11/Xvfb and Wayland/Weston startup smoke tests.
The 25-second keyring deadline retains unfinished jobs for late callbacks and
rejects additional keyring work until completion, preserving recovery journals.
Live desktop debugger attachment was denied by host ptrace policy; the original
window's exact stack could not be inspected.

Lizard and clang-tidy complexity gates pass. Filtering 1,000 accounts measured
0.376 ms (50 ms limit). The release SBOM, source archive, manifest, provenance
and checksums were refreshed, and the AppImage was replaced by atomic rename.
The previously running process is left untouched and must be restarted.

## Supplied A-Shield application icon

Replaced the master artwork with the user-supplied Satin A-Shield Authenticator
Icon.png, preserving it byte-for-byte. Regenerated nine transparent PNG sizes,
Windows ICO frames and the macOS ICNS container. All images decode; PNG sizes,
alpha and ICO frame sizes were checked. The small-size contact sheet and the
rebuilt About dialog were visually reviewed. The AppImage desktop icon matches
the new artwork. The focused About test and packaged X11/Wayland startup smoke
tests pass. Platform artwork is prepared for Windows/macOS; native binaries for
those platforms were not rebuilt. Release metadata and checksums were refreshed.

## High-resolution interface gallery

Replaced the four older previews with ten lossless PNG screenshots across all
nine themes and all three layouts. Light/Compact is the README's primary image;
the drag insertion and older copy-feedback screenshots were removed. Every
sample account is `user@example.com`, backed by synthetic secrets only.

The capture harness uses isolated Xvfb/Openbox sessions with native titlebars
and Qt's 2× display scale. Images are 2008 × 1360 or 2008 × 1680 pixels, captured
directly from the desktop without upscaling. All ten images were checked for
valid decoding, dimensions and complete titlebars; themes, text and layouts
were visually reviewed. Reproduction is documented in `docs/interface.md` and
`scripts/screenshots-linux.sh`. No application behavior or production vault data
was changed.

All six local CTest suites pass after the capture-harness changes. Lizard and
clang-tidy complexity checks, PNG validation and README link/render checks pass.

## Gallery and Actions preference

Removed Light/Cards from the published gallery and capture list. Light/Compact
remains the primary screenshot; eight other themes form a two-column, four-row
grid. GitHub Actions are disabled at repository level to conserve quota. Push,
pull-request and tag triggers were removed; workflows are retained for explicit
manual requests only.

## Public v0.1.0 local Linux release

The initial public release is built locally for Linux x86-64 using Ubuntu
24.04.5 LTS, Clang 18, Qt 6.4.2 and QtKeychain 0.14.2. GitHub Actions remain
disabled; no hosted build or attestation is used. The source tag, source archive,
manifest and local provenance identify the published revision.

The fresh Ubuntu Release build passes all six CTest suites (12.68 seconds).
All six ASan/UBSan suites pass (17.02 seconds). A 60-second local parser fuzz
check completes 121,931 runs without a sanitizer finding. Lizard and clang-tidy complexity
gates pass, and actionlint validates the manual-only workflow files. The locally
packaged AppImage passes X11/Xvfb and Wayland/headless Weston startup checks.
System keyring write/read/delete and repeated synthetic encrypted-vault
load/reorder/delete pass with both native and bundled Qt libraries. These
checks use temporary synthetic accounts and leave the user's collection alone.

A local benchmark measures 0.399 ms to filter 1,000 accounts (50 ms limit),
57 ms to load and show them, 0.2% idle CPU and 45,520 KiB RSS. Warm empty
startup samples are 33, 177, 57, 34 and 41 ms. Production keyring latency is
excluded from the 1,000-account benchmark. Raw results accompany the release.

The release has matching source, an SPDX SBOM, embedded dependency notices,
SHA-256 checksums and a local build record. Video soundtrack attribution is now
included in the top-level notices, and the icon's original provenance and
checksum are restored. A repeated redacted history scan reports only the same
20 previously reproduced synthetic-fixture matches, with no new findings.

Windows, macOS and ARM binaries remain pending native builds and package
acceptance. The published Linux build is unsigned and has no GitHub attestation.


## Native Artix pacman package (2026-10-07 UTC)

`aeris-0.1.0-2-x86_64.pkg.tar.zst` is a native package built locally from the
unchanged, checksum-verified v0.1.0 source archive. The isolated Artix builder
used only `system`, `world` and `galaxy`, GCC 16.2.1, Qt 6.11.2, QtKeychain
0.17.0, ZXing 3.1.1 and protobuf 36.1. All six CTest suites passed (12.89 seconds).
The package records build-time upstream versions for protobuf, Abseil and ZXing
to reject incompatible library versions. Host packages were not changed.

A separate clean Artix base container with KWallet installed accepted the
package with `pacman -U`, fetching the eight missing library/transitive packages
from `world`. GCC, G++, CMake, Ninja and Make remained absent. KWallet satisfied
the Secret Service dependency without installing gnome-keyring. Package file
integrity and desktop-file validation passed. All 30 files, eight icon sizes,
licenses and notices were checked; the executable is an ELF binary with no
build-directory RPATH, bundled shared libraries or AppImage. Its libraries all
resolved against the system. X11/Xvfb and Wayland/headless Weston startup checks
passed; missing optional cursor-theme diagnostics did not affect startup.

The build's native credential probe passed write/read/delete and repeated
synthetic encrypted-vault import/load/reorder/delete against the desktop's
KWallet Secret Service (`ksecretd`). Every test credential was cleaned up.
A synthetic previous-version package exercised pacman's upgrade from 0.1.0-1
to 0.1.0-2. Removal deleted application files and left KWallet, a synthetic
encrypted export and settings markers untouched in the isolated environment.
Real user accounts and the real Aeris installation were not modified.

The native package has a separate SPDX SBOM and `build-provenance.artix.json`
with the exact source and packaging revisions, container identity, installed
build packages, resolved external runtime library versions and acceptance
checks. Native package acceptance covers up-to-date Artix x86-64 only. Rolling
library ABI changes require rebuilding the package. GitHub Actions remained
disabled; the package is unsigned and has no GitHub build attestation.

## Native BuildLab Windows x64 (2026-10-10 UTC)

The local Windows builder produced `aeris_windows_amd64.zip` and
`aeris_windows_amd64-setup.exe` for Aeris 0.1.0 without GitHub Actions.
Acceptance used Windows 11 Pro 26H2, build 26300.9457, MSVC 19.44.35229.0,
Qt 6.10.2 and QtKeychain 0.17.0. The pinned vcpkg baseline supplied OpenSSL
3.6.5, libsodium 1.0.22, libzip 1.11.4, ZXing 2.3.0 and protobuf 6.33.4.

All five native CTest suites (core, import, storage, UI and order) passed in
45.01 seconds in the final rebuild, including the Return/Enter correction below.
The real Windows credential write/read/delete probe and repeated
synthetic encrypted-vault import/load/reorder/delete passed. Packaging passed
offscreen and native desktop launches from both an extracted ZIP and a silent
per-user installation, with the developer SDK removed from PATH. Uninstall
removed the application and retained an unrelated synthetic file.

The portable ZIP includes application-local MSVC runtime DLLs, QtKeychain and
both Windows and offscreen platform plugins. Its archive integrity and required
files were checked after collection, and every collected SHA-256 checksum
matched. Dependency notices, the SPDX SBOM, JUnit results and
`build-provenance.local.windows_amd64.json` accompany the packages in
`release-assets/`. Provenance identifies the source commit, dirty checkout
snapshot hash, dependency pins, checks, resources and full BuildLab log
(`20261010T035921Z-011547fc`). These are local unsigned packages; this work did
not publish them or create a GitHub attestation. Windows acceptance covers x64
on this Windows 11 builder; ARM remains untested.

Early runs exposed stale NTFS cache state restored by the old Windows
base's Fast Startup image. A fully shut down candidate replaced that base after
native, desktop and power-cycle verification. The old base, cache backup and
previous persistent desktop disk were preserved. Full shutdown now uses the
interactive worker when SSH lacks shutdown rights. The refreshed persistent
desktop cold-started and shut down successfully; subsequent disposable builders
restored all 17 cached dependency packages in 13–14 seconds. No workstation
reboot or host bootloader/kernel clock change was made.
The final Windows rebuild also recovered a stopped desktop task before the
queued job began. The controller now attempts one guarded task restart for
that case, and all 34 controller tests pass. Native inspection confirms that
the guard skips started jobs and healthy workers.

## Native keyboard and keychain corrections (2026-10-10 UTC)

The first Mac test run exposed a platform-specific Enter-to-copy failure:
Qt's macOS list view treats Return/Enter as editing keys instead of emitting
`activated`. Aeris now explicitly activates the selected account for an
unmodified Return or Enter. The UI regression test activates its window,
confirms keyboard focus, clears the clipboard before each key, and checks that
each key emits exactly one activation, copies a code and starts copy feedback.
The focused Mac test and all five Mac suites passed after this correction.

QtKeychain 0.17.0 delivers Apple backend completions through the main dispatch
queue. The console keychain probe now selects Qt's Core Foundation dispatcher
on macOS. Real write/read/delete and repeated synthetic encrypted-vault cycles
passed in the guest's GUI login session, including after locking its login
keychain. No insecure credential fallback or application keychain logging was
added.

The shared keyboard handling also passes all six Linux Release CTest suites
in 15.16 seconds with host Clang 23.1.1, Qt 6.12.0 and QtKeychain 0.17.0.
Lizard 1.17.31 and clang-tidy pass the maintained-function complexity gates.
These Linux checks cover the keyboard correction; they are not a new published
Linux package or a repeat of the earlier sanitizer campaign.

## Native BuildLab Intel macOS (2026-10-10 UTC)

The final fresh Mac build produced `aeris_macos_x64.dmg` and
`aeris_x64-osx-dynamic.app.tar.gz` for Aeris 0.1.0 without GitHub Actions or
manual intervention in the guest. Acceptance used macOS 15.8.1 (24H32),
Xcode 26.3, AppleClang 17.0.0.17000604, Qt 6.10.2 and QtKeychain 0.17.0,
with a macOS 13.0 deployment target. The pinned vcpkg baseline supplied
OpenSSL 3.6.5, libsodium 1.0.22, libzip 1.11.4, ZXing 2.3.0 and protobuf
6.33.4.

All five native CTest suites (core, import, storage, UI and order) passed in
71.43 seconds. The real Keychain write/read/delete probe and repeated synthetic
encrypted-vault import/load/reorder/delete passed in four seconds. Package
acceptance verified every Mach-O's Intel slice, rejected unresolved or external
non-system dylib paths, checked the bundle's ad-hoc signatures with strict deep
verification, and launched the app both offscreen and with native Cocoa from
the mounted DMG after removing developer library and plugin paths. The DMG
verified and detached successfully.

The collected app archive passed an integrity read and includes QtKeychain,
Cocoa and offscreen plugins. Every collected SHA-256 checksum matched. The
SPDX SBOM, JUnit results and `build-provenance.local.macos_x64.json` accompany
the packages in `release-assets/`. Provenance identifies run
`20261010T042240Z-da4aeb14`, source commit
`fd5263eb23c54528a27da083a3a7fafc267c565e` with uncommitted changes, and snapshot
SHA-256 `5064640bed583e6480e71e1e319f0ecc81294dc2f84fef7941d5a1635ea7feed`.

An earlier two-vCPU guest panicked with a non-monotonic scheduler-time error.
The final build used one guest vCPU, one compiler job and 8 GiB RAM while
preserving the existing host CPU pin and memory headroom. No host bootloader
or kernel clock setting changed and the workstation was not rebooted. Both
disposable build instances were reset after successful collection; the shared
lock is free and both persistent desktops are shut off. These are local
packages without publisher signatures, notarization or GitHub attestations.
Apple silicon and universal runtime acceptance remain untested.

## Windows and Intel Mac release additions (2026-10-10 UTC)

The accepted packages, SPDX SBOMs, native JUnit results and local build records
were added to the existing GitHub v0.1.0 release. Existing Linux/Artix packages,
their source archive and build records were preserved; release checksums and
notes were extended for the new assets. GitHub Actions remained disabled.

The native packages were built from a dirty checkout based on
`fd5263eb23c54528a27da083a3a7fafc267c565e`, including the keyboard correction
and local packaging changes above. The original v0.1.0 tag was not moved.
`aeris-v0.1.0-native-source.tar.gz` is a separate publication snapshot captured
after acceptance, including later release documentation. It is not byte-identical
to the transient BuildLab archives whose hashes appear in build provenance.
`native-source-manifest.json` records its files and hashes and the accepted runs.


## Artix pacman package rebuild for ZXing 3.2.0 (2026-11-28 UTC)

`aeris-0.1.0-2` required exactly `zxing-cpp=3.1.1`, which blocked system
upgrades once Artix moved to ZXing 3.2.0. ZXing 3.1.1 and 3.2.0 both ship the
SONAME `libZXing.so.4`, so the exact pin was stricter than the ABI requires.
`aeris-0.1.0-3` now requires `zxing-cpp>=` its build version; protobuf and
Abseil keep exact pins because their SONAMEs change with each release.

The package was rebuilt from the unchanged, checksum-verified v0.1.0 source
archive in an isolated Artix container using only `system`, `world` and
`galaxy`, with Qt 6.12.1, ZXing 3.2.0, protobuf 36.1 and Abseil 20260817.0.
All six CTest suites passed. Its dependencies are `zxing-cpp>=3.2.0`,
`protobuf=36.1` and `abseil-cpp=20260817.0`. The clean-container install,
desktop and KWallet acceptance checks recorded above for 0.1.0-2 were not
repeated for this rebuild, and its SBOM and provenance files were not
regenerated.

SHA-256: `dcbdd56f7072ed4c0cedd887d4b037d96a313b05b5e9a618840398af30119090`


## Local v1.0.4 BuildLab release verification (2026-12-10 UTC)

Aeris 1.0.4 updates the dependency baseline to vcpkg `1b8684647ee9b939927db3af292056024fdf68f9` (`protobuf 7.36.2#1`, `abseil 20260107.1#4`, `nu-book-zxing-cpp 3.2.1`, `openssl 3.5.10`, `libsodium 1.0.22#1`, `libzip 1.11.4`, `zlib 1.4`, `bzip2 1.0.8#6`), QtKeychain `0.18.0` (`e86bc3cbb50b172be61ed857803a372412b6ad85`), and current rolling Artix/Arch packages (`protobuf=36.2`, `abseil-cpp=20260817.0`, `zxing-cpp>=3.2.1`, `qtkeychain-qt6 0.18.0`, `openssl 4.1.1`). All packages were built locally through BuildLab and local Artix container tooling without GitHub Actions.

- **Linux amd64 AppImage** (`linkula-linux-x64`, run `20261210T051152Z-d9b031f8`): Ubuntu 24.04 / Qt 6.4.2 + vcpkg static deps. All 6 CTest suites passed, XCB/Wayland plugins verified, SPDX SBOM validated, and Xvfb/X11 packaged smoke test passed.
- **Linux arm64 AppImage** (`linkula-linux-arm64` cross-build run `20261210T043250Z-4d9dfca4` + `linux-arm64-emulated` full-system AArch64 VM run `20261210T043656Z-6ebcdbe6`): All 6 native AArch64 test suites passed (`core` 25/25, `import`, `storage`, `ui` 88/88, `order` 19/19, `keyring_unavailable`), exposing and verifying the `AccountView` Cards-layout scrollbar width fix. Bundled XCB + Wayland plugins and SPDX SBOM passed checks, and the packaged AppImage passed native AArch64 Xorg (`DISPLAY=:0`) smoke launch.
- **Windows amd64 ZIP + NSIS installer** (`windows-x64` VM, run `20261210T110241Z-b9503867`): MSVC 14.44 + Qt 6.10.2 + vcpkg dynamic deps. All 5 native CTest suites, `keychain_probe`, PE `0x8664` audit, SPDX SBOM validation, portable ZIP offscreen + native Windows GUI smoke tests, and NSIS silent install/GUI-smoke/uninstall checks passed.
- **Windows arm64 ZIP + NSIS installer** (`windows-x64` VM, run `20261210T111733Z-37676fe5`): Cross-compiled with MSVC 14.44 ARM64 + LLVM clang ASM for OpenSSL + Qt 6.10.2 ARM64. Every staged PE verified `0xaa64` except MSVC's `vcruntime140_1.dll`, which verified as an ARM64X/CHPE hybrid PE via `dumpbin /headers /loadconfig`. SPDX SBOM validation and NSIS silent install/uninstall checks passed on Windows x64; ARM64 Windows hardware execution was not performed.
- **macOS universal DMG** (`macos-external-arm64` Apple M4 Mac mini, run `20261210T115432Z-6ed8de4d`): Built both `arm64-osx-dynamic` and `x64-osx-dynamic` slices with Qt 6.10.2 universal. All 5 native Apple Silicon CTest suites passed (`keychain_probe` skipped over non-interactive SSH with exit 77), universal `lipo` merge + both `x86_64`/`arm64` Mach-O and `@rpath` bundle audits passed, deep strict ad-hoc `codesign` verified, SPDX SBOM validated, and mounted DMG passed both offscreen and native Cocoa GUI smoke launches. The `x86_64` slice was cross-compiled and Mach-O-audited without Intel Mac execution.
- **Artix / Arch x86-64 pacman package** (`aeris-1.0.4-1-x86_64.pkg.tar.zst`): Built cleanly from the tagged `aeris-v1.0.4-source.tar.gz` archive in an isolated `docker.io/artixlinux/artixlinux:base-devel` container with all 6 CTest suites passing and verified in a clean container `pacman -U` install check.

Packages remain unsigned / unnotarized without GitHub Actions attestations.


## Local v1.0.5 BuildLab release verification (2026-12-18 UTC)

Aeris 1.0.5 eliminates the `protobuf` and `abseil-cpp` dependencies completely by replacing `libprotobuf-lite` / `protoc` with a self-contained C++20 wire decoder (`src/import/migration.h`, `src/import/migration.cpp`) for Google Authenticator `otpauth-migration://` payloads. Pinned vcpkg dependencies are now `nu-book-zxing-cpp 3.2.1`, `openssl 3.5.10`, `libsodium 1.0.22#1`, `libzip 1.11.4`, `zlib 1.4`, `bzip2 1.0.8#6` plus QtKeychain `0.18.0`. All packages were built locally through BuildLab and local Artix container tooling without GitHub Actions.

- **Quality & sanitizer gates** (`linkula-linux-x64`, runs `20261218T060415Z-3a0eb204` & `20261218T060542Z-4b42e822`): Debug GCC CTest 6/6 passed (including new `migrationWireValid` and `migrationWireMalformed` wire-decoder unit tests), ASan+UBSan CTest 6/6 passed, Lizard 1.17.31 confirmed CCN ≤ 10 for all maintained C++ functions, `clang-tidy` confirmed cognitive complexity ≤ 15 on `src/import/migration.cpp` and `src/import/google.cpp`, and `ldd` confirmed zero `protobuf` or `absl` linkage.
- **Linux amd64 AppImage** (`linkula-linux-x64`, run `20261218T061106Z-145f56c5`): Ubuntu 24.04 / Qt 6.4.2 + vcpkg static deps. All 6 CTest suites passed, XCB/Wayland plugins verified, SPDX SBOM validated (zero protobuf/abseil), and Xvfb/X11 packaged smoke test passed.
- **Linux arm64 AppImage** (`linkula-linux-arm64` cross-build run `20261218T061254Z-2c69cb78` + `linux-arm64-emulated` full-system AArch64 VM run `20261218T073206Z-241626a9`): All 6 native AArch64 test suites passed (`core`, `import`, `storage`, `ui`, `order`, `keyring_unavailable`), XCB + Wayland plugins and SPDX SBOM validated (zero protobuf/abseil), and packaged AppImage passed native AArch64 Xorg (`DISPLAY=:0`) smoke launch.
- **Windows amd64 ZIP + NSIS installer** (`windows-external-x64` physical Windows 11 builder, run `20261218T063431Z-354f58d8`): MSVC 14.44 + Qt 6.10.2 + vcpkg dynamic deps. All 5 native CTest suites passed (`keychain_probe` skipped over non-interactive SSH with exit 77), PE `0x8664` audit and SPDX SBOM validation (zero protobuf/abseil) passed, portable ZIP `offscreen` + `windows` GUI smoke tests passed, and NSIS silent install/GUI-smoke/uninstall checks passed.
- **Windows arm64 ZIP + NSIS installer** (`windows-x64` VM, run `20261218T080633Z-1e09f78f`): Cross-compiled with MSVC 14.44 ARM64 + Qt 6.10.2 ARM64. Every staged PE verified `0xaa64` (with `vcruntime140_1.dll` verified ARM64X hybrid PE), SPDX SBOM validated (zero protobuf/abseil), and NSIS silent install/uninstall checks passed on Windows x64; ARM64 Windows hardware execution was not performed.
- **macOS universal DMG** (`macos-external-arm64` Apple M4 Mac mini, run `20261218T061124Z-9a4ec573`): Built both `arm64-osx-dynamic` and `x64-osx-dynamic` slices with Qt 6.10.2 universal in 5m 49s. All 5 native Apple Silicon CTest suites passed (`keychain_probe` skipped over non-interactive SSH with exit 77), universal `lipo` merge + both `x86_64`/`arm64` Mach-O and `@rpath` audits passed, deep strict ad-hoc `codesign` verified, SPDX SBOM validated (zero protobuf/abseil), and mounted DMG passed Cocoa GUI smoke launch.
- **Artix / Arch x86-64 pacman package** (`aeris-1.0.5-1-x86_64.pkg.tar.zst`): Built cleanly from the tagged `aeris-v1.0.5-source.tar.gz` archive in an isolated `docker.io/artixlinux/artixlinux:base-devel` container with all 6 CTest suites passing, zero `protobuf` / `abseil-cpp` dependencies in `.PKGINFO` (`zxing-cpp>=3.2.2`, zero exact `=` pins), and verified in a clean container `pacman -U` + `ldd` + offscreen smoke check.

Packages remain unsigned / unnotarized without GitHub Actions attestations.
