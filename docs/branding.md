# Aeris artwork

The master icon is `assets/aeris-master.png` (1254 × 1254, RGBA), a byte-for-byte copy of the user-supplied **Satin A-Shield Authenticator Icon.png**, selected on 2026-10-06.

Master SHA-256: `82e440d8ae1a0a109be8cc82269fa8190e2a2ed61b9cb92351e7b36f20910089`.

Run `python3 scripts/icons.py` to generate:

- Linux desktop icons: `assets/icons/` (16–1024 pixels)
- Windows icon: `assets/aeris.ico`
- macOS icon: `assets/aeris.icns`
- Size preview: `assets/icon-readability.png` (16–128 pixels)

The window icon and About logo use the 256-pixel PNG, embedded into the binary at build time by `scripts/embed-assets.py` together with the GPL-3.0 license text and third-party notices. The AppImage embeds the Linux desktop icon. Generated icons preserve the master's colors and transparency.

## Brand artwork archive

Bundled service logos ship in `brands.pak`, a deterministic uncompressed ZIP archive built at compile time by `scripts/pack-brands.py` from `assets/brands/` and read at runtime through libzip. The 2,949 standard PNGs come from [selfh.st/icons](https://selfh.st/icons) under CC-BY-4.0, plus 15 supplemental service logos that retain their respective owners' rights. Attribution and license texts are in `THIRD_PARTY_NOTICES.md` and `licenses/`; `assets/brands/catalog.json` records source and output checksums. Aeris resizes the standard artwork to at most 128×128, preserving aspect ratio, alpha and colors. No network access is needed or made for service artwork.
