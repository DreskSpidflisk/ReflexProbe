# FLTK 1.4.5

The expected source archive for both ReflexProbe Remote client platforms is
`fltk-1.4.5-source.zip`, the GitHub-generated ZIP of upstream tag
[`release-1.4.5`](https://github.com/fltk/fltk/tree/release-1.4.5).

- Upstream archive: https://github.com/fltk/fltk/archive/refs/tags/release-1.4.5.zip
- SHA-256 (recorded by the maintainer): `44acb437ceec11c776ef64f2025b3b50ac99d5c14ddb11e064532e2bf609b7a0`
- Extracted top-level folder: `fltk-release-1.4.5/`

Keep the archive unmodified and preserve all upstream license and copyright
notices, including bundled third-party components. FLTK uses the LGPL with
[a static-linking exception](https://www.fltk.org/doc-1.4/intro.html).
The archive is not relicensed under the ReflexProbe license.

Extract into `ThirdParty/FLTK/` (capitalization matters on Linux). The
extracted source tree and any nested build/install outputs are ignored by
Git. See the [Windows and Linux build instructions](../../Remote/README.md#native-client-build).
The Windows project defaults to the local FLTK installation at
`ThirdParty/FLTK/fltk-release-1.4.5/install-msvc-x64/`.
