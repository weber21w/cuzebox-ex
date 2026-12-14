# Native downloads and writable data

The native release workflow is `.github/workflows/release.yml`. A manual run
builds downloadable Actions artifacts. Pushing a `v*` tag builds the same matrix
and creates a **draft** GitHub release only after every package job succeeds.
Draft publication is a separate review step. This workflow does not merge PRs.

Each release also carries every package under a name without the version
(`CUEX-windows-x86_64.zip` beside `CUEX-v2026.12.12-windows-x86_64.zip`,
written by `tools/latest_release_names.py`), so these links always download the
newest published release (drafts and pre-releases are skipped by GitHub):

- https://github.com/weber21w/cuzebox-ex/releases/latest/download/CUEX-windows-x86_64.zip
- https://github.com/weber21w/cuzebox-ex/releases/latest/download/CUEX-linux-x86_64.AppImage
- https://github.com/weber21w/cuzebox-ex/releases/latest/download/CUEX-linux-x86_64.tar.gz
- https://github.com/weber21w/cuzebox-ex/releases/latest/download/CUEX-linux-aarch64.AppImage
- https://github.com/weber21w/cuzebox-ex/releases/latest/download/CUEX-linux-aarch64.tar.gz
- https://github.com/weber21w/cuzebox-ex/releases/latest/download/CUEX-macos-arm64-unsigned.zip
- https://github.com/weber21w/cuzebox-ex/releases/latest/download/CUEX-macos-x86_64-unsigned.zip
  (once Developer ID signing is set up, see "macOS signing" below, these are
  `CUEX-macos-arm64.zip` and `CUEX-macos-x86_64.zip`)
- https://github.com/weber21w/cuzebox-ex/releases/latest/download/CUEX-rg40xx-stock.zip

Each has a matching `-SHA256SUMS.txt` that lists the version-less names.

The reusable `.github/workflows/macos.yml` also runs Mac builds/tests on pushes
to `main` and `codex/**`, pull requests, or manual dispatch. The release workflow
calls the same jobs, so test artifacts and release artifacts use the same recipe.
Both Apple Silicon and Intel jobs run the native core/GUI regressions, independent
PNG/video decoding, a packaged headless session, and an actual Cocoa-window
launch of the extracted app. The bundle signature and its bundled-library paths
are checked again after launch. Runner audio uses SDL's dummy driver; actual
audio devices/controllers/serial hardware still require desktop testing.
Bundle creation, packaged headless recording, and Cocoa launch are separately
timed stages. FFmpeg is cached by architecture, SDK/x264 version and the pinned
recipe; the cache is saved after a successful helper build even if a later test
fails. Build/FFmpeg/package diagnostics are retained as separate `debug-macos-*`
artifacts, including on failure. Release collection includes only `cuex-*`
package artifacts, so diagnostic logs do not become release downloads. The collector
accepts differing gzip streams only when their uncompressed CUEX source TAR
bytes match exactly. It verifies each original manifest hash and rewrites the
final SHA256SUMS to the selected shared archive. Different source payloads or
binary assets still stop release assembly.

| Target | Artifact | Initial support |
| --- | --- | --- |
| Windows x86-64 | ZIP, required DLLs and FFmpeg | Windows 10+, portable by default |
| Linux x86-64 | AppImage and relocatable tar.gz | Ubuntu 22.04/glibc 2.35 baseline and newer compatible systems |
| macOS arm64 | CUEX.app in an unsigned-test ZIP | macOS 15+, requires a successful Mac runner build/test |
| macOS x86-64 | Separate Intel app ZIP | macOS 15+, requires a successful Mac runner build/test |

Flatpak is not part of this first release pipeline. PortMaster packaging remains
separate and keeps its existing launch behavior. No personal ROMs, live configs,
credentials, saves, EEPROM, SD directories or recordings are packaged.

## Storage modes

Desktop executables without a marker file (a plain `make`) use the same
per-user directory as installed packages, so launching from different places
does not scatter files. They keep using the working directory when:

- it already contains a `config.cfg`;
- `--headless` or `--config` is given, so automated runs stay isolated;
- the build targets a handheld (AArch64, RGB30 or PortMaster); or
- the per-user directory cannot be used.

Packaged executables identify their defaults with small marker files:

- `cuex-user-data` in the resource directory selects installed mode.
- `cuex-portable` beside the executable selects portable mode.
- Explicit command-line mode choices override these package markers.

The per-user directory is typically `~/.local/share/cuzebox-ex/` on Linux,
`~/Library/Application Support/cuzebox-ex/` on macOS, and
`%APPDATA%\cuzebox-ex\` on Windows. Earlier packages used `uzenet/CUEX` in the
same place; that directory stays in use if it exists and the new one is empty
or missing. The chosen directory becomes the process working directory, so relative settings, captures and FFmpeg temporary files are writable without
modifying an AppImage mount, signed app bundle or installation directory.

`config.cfg`, `roms/`, `savestates/`, `screenshots/`, `video/`, profiles and other
relative output paths live here. The package supplies clean defaults and theme
templates. They are copied with exclusive creation: existing config files and
user-edited themes are never replaced. Distribution builds default their
localhost API/web server off; the GUI setting or explicit headless/API flags
can enable it.

Portable Windows ZIPs keep data beside the executable. AppImage `--portable`
uses the original AppImage's directory, not its temporary mount. For macOS or
any read-only installation, `--data-dir` is the preferred way to choose a
portable writable directory outside the app bundle.

```text
cuzebox --user-data
cuzebox --data-dir /path/to/writable/CUEX
cuzebox --portable
cuzebox --data-dir /path/to/writable/CUEX --print-paths
cuzebox --data-dir /path/to/writable/CUEX --config /path/to/config.cfg game.uze
```

`--print-paths` initializes the selected storage mode and reports JSON with
`mode`, `config`, `data` and `resources`, then exits. `--resource-dir` overrides
the read-only template/resource source. These are native launch choices, not
saved preferences. `--help` lists them.

Command-line ROM and explicit config paths are resolved **before** changing
working directory. An explicitly loaded ROM's containing directory remains the
virtual SD root, including sibling files and subdirectories, unless a
`uzedisk` folder sits beside the ROM: that folder is then the SD root, writable. Package/user-data
directories are not substituted for that root. With no ROM, installed/portable
packages expose their writable `roms/` directory to the built-in Bootloader 5.
EEPROM and game-side SD writes retain their existing ROM-adjacent semantics.

`RomPath` is the ROM library and receives downloads. Loading a game elsewhere
only changes `RomBrowsePath`, the folder where the ROM picker opens next.

Old developer configs are not silently imported into an installed profile.
Use an absolute `--config` path or copy the desired config deliberately. Relative
paths inside that config are relative to the selected working directory; use
absolute SavePath/ROM/screenshot paths when retaining existing external data.
No old save directories are moved or deleted. The nested-state compatibility
fallback described in `preference-persistence.md` still applies.

## Updates

At start, CUEX asks GitHub for the newest release, in the background: start-up
never waits for it, and nothing is installed unless someone asks. Ways to turn
it off:

- **CONFIG > GUI > CHECK FOR UPDATES AT START**, saved (`CheckForUpdates=0` in
  the config file);
- `EMU_SET check_for_updates 0` over the API, the same saved setting;
- `--no-update-check` on the command line, for this run only.

Turning it off (GUI or API) during a run also ignores a check still in
progress and hides a newer release already found. `EMU_STATUS` reports
`check_for_updates` (the saved setting), `update_check` (this run: `off`,
`checking`, `done` or `stopped`) and `newer_release` (the tag, or empty).
Headless runs and development builds never ask. When a newer release is out,
CUEX says so. **CONFIG > GUI** and the
lobby then show **INSTALL IT NOW** where this copy can update itself, and
**GET THE NEW VERSION** (the release page) where it can't.

**INSTALL IT NOW** downloads the package from that release over https. It
checks the package against the release's `SHA256SUMS` file, and changes nothing
if they differ or the download fails. Then it installs the package:

- **Linux AppImage:** the AppImage file is replaced (through a symlink too). The
  running copy keeps working, and **RESTART CUEX** starts the new one with the
  same arguments. This needs a folder you can write to.
- **Windows package:** the program files in the package's folder are replaced.
  `config.cfg`, existing theme files, and everything the package doesn't carry
  (ROMs, saves, screenshots) are kept. Files in use can't be overwritten, so
  each replaced file is renamed to `*.old`, and the next start deletes them
  along with the `update` folder. If any file can't be moved, all of them are
  put back. Unpacking uses the `tar` that comes with Windows 10 and later. A
  copy installed where you can't write, such as Program Files, uses the release
  page instead.
- **macOS, Linux tarballs, handhelds and the browser** use the release page
  (macOS packages are not signed, so replacing one would trip Gatekeeper). The
  lobby site keeps its browser emulator current.

## Building packages locally

Use separate object directories for platforms/profiles. Set `VER_DATE` to the
source/release date; CI derives it from the tagged commit. Distribution builds
use `EXTRA_CFLAGS=-DCUEX_DISTRIBUTION=1`.

```sh
make -j4 TSYS=linux OBD=_obj_/release OUT=_obj_/release/cuzebox \
  EXTRA_CFLAGS=-DCUEX_DISTRIBUTION=1 VER_DATE=0x20261101
bash packaging/release/build-ffmpeg.sh _obj_/ffmpeg
python3 tools/release_package.py build --platform linux --version preview \
  --binary _obj_/release/cuzebox \
  --ffmpeg _obj_/ffmpeg/prefix/bin/ffmpeg \
  --ffprobe _obj_/ffmpeg/prefix/bin/ffprobe --out dist/linux
```

The helper build needs a native C toolchain, make, pkg-config, nasm and x264
development files. It builds the pinned FFmpeg source with only CUEX recording,
decoding and verification components. AppImage tools/runtime and FFmpeg input
are SHA256-verified against `packaging/release/tools.lock.json`. If an upstream
continuous tool asset changes, verification fails; review the new official
asset and update the lock explicitly rather than disabling verification.

Linux uses linuxdeploy for shared-library closure and appimagetool with a pinned
runtime. Bundling does not remove the glibc/kernel/graphics-driver compatibility
baseline. The tar.gz fallback contains `CUEX/AppRun`; it requires no FUSE.
The AppImage can also use `APPIMAGE_EXTRACT_AND_RUN=1` on hosts without FUSE.
The release builds both `--arch x86_64` (ubuntu-22.04) and `--arch aarch64`
(GitHub's ubuntu-22.04-arm runner), each natively with its own pinned tools.

On Windows, build with MinGW64 and pass `--platform windows`, the `.exe` paths,
and `--dependency-dir C:/path/to/mingw64/bin`. The packager follows PE imports,
copies non-system DLLs, and fails if a required dependency cannot be resolved.
Recording requires an FFmpeg build with libx264 and AAC; the CI helper recipe
provides this. ffprobe is optional in packages, useful for diagnostics/tests.
Linux hosts with MinGW-w64 can also build the Windows helper with
`bash packaging/release/build-windows-ffmpeg.sh /tmp/cuex-win-helper`.
This cross-build pins and statically links x264, keeps its original license,
and adds the matching x264 source archive to the package output. Native CI
uses the platform's x264 development package instead.
The Windows and macOS CI profiles set `FLAG_REMOTE_ROMS_LIBCURL=0` and use the
OS-provided curl helper for remote ROM downloads, retaining the OS certificate
store instead of depending on a builder's OpenSSL/CA installation. Linux uses
bundled libcurl with the target distribution's standard CA certificate files.

On macOS, use native Apple Silicon/Intel runners and GNU make (Apple's bundled
make is too old for these build rules):

```sh
brew install sdl2 x264 pkg-config nasm make
export PATH="$(brew --prefix make)/libexec/gnubin:$PATH"
export MACOSX_DEPLOYMENT_TARGET=15.0
make -j4 TSYS=macos OBD=_obj_/release OUT=_obj_/release/cuzebox \
  FLAG_REMOTE_ROMS_LIBCURL=0 EXTRA_CFLAGS=-DCUEX_DISTRIBUTION=1 VER_DATE=0x20261102
bash packaging/release/build-ffmpeg.sh _obj_/ffmpeg
python3 tools/release_package.py build --platform macos --arch "$(uname -m)" \
  --version preview --binary _obj_/release/cuzebox \
  --ffmpeg _obj_/ffmpeg/prefix/bin/ffmpeg --ffprobe _obj_/ffmpeg/prefix/bin/ffprobe
```

The packager builds CUEX.app, follows Mach-O
dependencies, rewrites library references into Contents/Frameworks, includes
helpers/resources, creates an icon and Info.plist, and ad-hoc signs the result.
When the SDK supplies sdl2-compat, its dynamically loaded SDL3 runtime and its
dependencies are also bundled; installed Homebrew libraries are not required.
By default it does **not** use Developer ID or notarize: the packages are
explicitly labeled `-unsigned` test packages (not a Universal 2 build), and
Gatekeeper asks the player to approve them.

### macOS signing (optional)

With these repository secrets (Settings > Secrets and variables > Actions),
`macos.yml` signs with your Developer ID, using the hardened runtime and a
secure timestamp, notarizes with Apple, and staples the ticket. The ZIP is then
named `CUEX-<tag>-macos-<arch>.zip`, without `-unsigned`, and the latest link
becomes `…/releases/latest/download/CUEX-macos-arm64.zip`. Without the secrets
(and in pull requests from forks) nothing changes.

| Secret | What it is |
| --- | --- |
| `MACOS_CERTIFICATE_P12` | The "Developer ID Application" certificate and its private key, exported from Keychain Access as .p12, then base64 (`base64 -i cert.p12 \| pbcopy`) |
| `MACOS_CERTIFICATE_PASSWORD` | The password chosen when exporting the .p12 |
| `MACOS_SIGNING_IDENTITY` | The certificate's name, e.g. `Developer ID Application: Your Name (TEAMID)` |
| `MACOS_NOTARY_KEY_P8` | An App Store Connect API key (Users and Access > Integrations, "Developer" access) .p8 file, base64 |
| `MACOS_NOTARY_KEY_ID` | That key's ID |
| `MACOS_NOTARY_ISSUER` | The issuer ID shown above the keys |

A Developer ID certificate needs a paid Apple Developer Program membership.
Signing alone without the three notary secrets still produces a `-unsigned`
ZIP, because Gatekeeper rejects un-notarized apps the same way. The packager
reads `CUEX_MACOS_SIGN_IDENTITY`, `CUEX_NOTARY_KEY` (a .p8 path),
`CUEX_NOTARY_KEY_ID` and `CUEX_NOTARY_ISSUER` for a local signed build.
The workflow imports the certificate into a temporary keychain and deletes it
and the key files after the build. BUILDINFO.json records which signing was used.

Supported Mac releases should still be tested on actual Mac
desktops/controllers/serial devices.

## Provenance and verification

Every package includes `BUILDINFO.json`: version, architecture, source-file
hashes/tree hash, input executable/helper hashes and helper version. Input
hashes precede dependency relocation and signing; SHA256SUMS verifies the final
downloads. A Git revision
is recorded only when the source directory itself is the Git root. An unrelated
parent checkout is never presented as the revision of the active nested source.
The CUEX source archive is deterministic across the build matrix; conflicting
same-name artifacts cause collection to fail instead of overwriting sources.
SHA256SUMS files cover download artifacts. The pinned FFmpeg source archive is
also included when the helper was built by the provided recipe. Dependency
notices accompany the app; SDK/runtime libraries retain their own licenses.

```sh
python3 tools/test_runtime_paths.py _obj_/release/cuzebox
python3 tools/test_headless_api.py _obj_/release/cuzebox
python3 tools/test_release_tools.py
python3 tools/test_release_package.py --linux dist/linux/*.AppImage
python3 tools/test_release_package.py --windows dist/windows/*windows*.zip
python3 tools/test_release_package.py --macos dist/*macos*.zip
python3 tools/test_macos_app.py dist/*macos*.zip
```

Package smoke tests start extracted payloads with a clean PATH, create a PNG,
record through the bundled FFmpeg, and confirm writable files stay in user data.
Runtime-path tests cover old launches, markers, preserved files, explicit config,
relative ROM arguments, save-state writes and the actual virtual SD sibling file.
Mac dependency traversal also has host-independent tests; these do not replace
running the macOS job. No macOS package should be advertised as tested until
the corresponding runner and subsequent desktop testing have succeeded.

## Local checkpoint: November 1, 2026

The Windows and Linux preview payloads are under `dist/windows/` and
`dist/linux/`, version `2026.11.01-preview`. Both were tested on this Windows
host and WSL Ubuntu 22.04, including runtime paths, API startup, PNG capture
and a real MP4 recording with a clean PATH. This does not establish desktop,
controller or serial-device compatibility across every distribution.
The macOS jobs have not run yet. No release or workflow was pushed or
published as part of this local checkpoint.
