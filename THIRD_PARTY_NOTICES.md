Aeris is licensed under the GNU General Public License v3.0 only (GPL-3.0-only).
Export adapters are independently written; upstream format references are
documented in docs/formats.md. No authenticator source implementation is
incorporated.

Bundled runtime dependencies retain their own licenses:

Nuski (Core, Gfx, Window, GPU, UI, Desktop, Agent): GPL-3.0-only OR
LicenseRef-Nuski-Commercial (Copyright 2026 Cyber System Technologies LLC).
Derived Unicode and CLDR data tables bundled in Nuski carry the Unicode
License v3 (Unicode-3.0). Aeris distributes under GPL-3.0-only.
OpenSSL 3: Apache-2.0.
libsodium: ISC.
libzip: BSD-3-Clause.
ZXing-C++: Apache-2.0.

Full license texts, dependency versions and source locations accompany the
packages under licenses/ and in the SPDX SBOM:
Nuski: https://github.com/cyberfracture/nuski
OpenSSL: https://github.com/openssl/openssl
libsodium: https://github.com/jedisct1/libsodium
libzip: https://github.com/nih-at/libzip
ZXing-C++: https://github.com/zxing-cpp/zxing-cpp

## Unicode License v3 Notice (via Nuski)

Nuski includes derived data tables generated from Unicode Character Database
and CLDR files governed by the Unicode License v3 (see
`licenses/Unicode-3.0.txt`). Copyright © 1991-2026 Unicode, Inc. All rights
reserved. Distributed under the Terms of Use in
https://www.unicode.org/copyright.html.

Transitive dependencies are enumerated in each package's SBOM and license
bundle. Build tools and synthetic fixture generators are not app runtime
components.

## Service logo artwork

The bundled standard PNG collection is by [selfh.st/icons](https://selfh.st/icons),
from [selfhst/icons revision 2053b70b283ffed5f2cc1424d1e17d9c554a846d](https://github.com/selfhst/icons/tree/2053b70b283ffed5f2cc1424d1e17d9c554a846d),
under Creative Commons Attribution 4.0 International (CC-BY-4.0).
The complete license is in `licenses/selfhst-icons-CC-BY-4.0.txt`.
Aeris resized the standard artwork to at most 128×128 pixels and optimized PNG
encoding, preserving aspect ratio, alpha and colors. Source and derived asset
SHA-256 checksums are in `assets/brands/catalog.json`. Logos and trademarks
belong to their respective owners; inclusion does not imply endorsement.
Aeris's implementation is GPL-3.0-only licensed.

## Supplemental service logos

Additional service logos come from the [2FA Directory](https://2fa.directory)
contributors at revision `92d901f308ed6adc07b2415377b011c7dd544b13` and from the
Rocket Money, tastytrade, MySonicWall and DWService websites. The images belong
to their respective copyright and trademark owners and are used for service
identification. They are not covered by Aeris's GPL-3.0-only license or the
selfh.st collection's CC-BY-4.0 license. The 2FA Directory explicitly excludes
its images from its repository's MIT license. See
`licenses/brand-supplement-NOTICE.md` and the retained upstream license/image
policy for attribution and details. Exact source URLs, original files and
SHA-256 checksums are recorded in `assets/brand-sources`; output checksums are
in `assets/brands/catalog.json`. The artwork is rasterized/resized to at most
128×128 pixels, preserving its colors and proportions, and bundled offline in
`brands.pak`.

## Demo video soundtrack

`docs/media/aeris-demo-14s.mp4` includes an excerpt of **Classical 7** by
**Jonny S.**, Mixkit recording 714. The soundtrack retains its third-party
copyright and is not covered by Aeris's GPL-3.0-only license. The finished
synchronized video and its documentation accompany the source archive; the
music is not bundled in the application. See
[video provenance and music license](docs/media/aeris-demo-14s.md) for source
links, the Mixkit Stock Music Free License, and reuse restrictions.
