# ATHENA Player

Export a slide document via **File > Export > ATHENA Player slideshow (.atp)**.
The Player opens ATP, not editable ATH files. No vault or installed ATHENA
is needed. Choose a file and a display mode, then Play. Use the arrow keys
to step, B for black, Escape to close. Right-click for sections and the
phone presenter. The HTTPS listener starts only on request and requires local
approval.

A section, subsection or subsubsection marker introduces the following slide
with a frosted cover. Advance to reveal the slide, or step back to revisit
the cover. Consecutive markers each get a stop; trailing markers with no
slide to introduce do not. The outline, section menu and presenter navigate
these stops without changing the folios printed on the slides.

Styles can define the one-argument macros `slide-cover-section`,
`slide-cover-subsection` and `slide-cover-subsubsection` for their title
typography, and `slide-cover-tint` for the glass color. Covers are baked into
ATP at export; re-export older decks to include them.

The phone's **Motion laser** uses its gyroscope and requires a secure browser
context. **Recenter** places the existing laser dot at the center of the slide.
The Player and editor generate a shared local CA for the OS user on first use.
Transfer the public `ATHENA-Presenter-CA.cer` shown in the controller dialog
to the iPhone, install it, then enable full trust in Settings > General >
About > Certificate Trust Settings. Do this once, not once per network.
The server certificate covers the computer's interface addresses and is
reissued under the same CA when needed. After DHCP changes the address, use
the new controller URL. The editor also accepts a manually supplied PEM pair.

To use an existing reverse proxy instead, set
`ATHENA_PRESENTER_HTTPS_ORIGIN=https://slides.example.org` before launching
the Player and point the trusted HTTPS reverse proxy for that origin at
`http://127.0.0.1:48726`, preserving the public Host header. In this mode the
Player listens only on loopback; the phone must trust the proxy's certificate.

Export from the open vault to retain its presentation colors. For command-line
export, select the vault explicitly:

```sh
ATHENA --vault /path/to/vault -C /path/to/vault/slides.ath slides.atp
```

With “Take preferences with vault” enabled in the exporting profile, this uses
the same palette as opening the vault in the editor. The resolved background
and object fills travel in the ATP; the vault preferences file does not.

## Format and implementation

Version 1 starts with ASCII ATP1 and a Qt qCompress block (big-endian
uncompressed size, then zlib). Its UTF-8 JSON describes pages in fixed logical
coordinates. Each consecutive paint run carries self-contained SVG, its
object-owner chain and bounds in page coordinates. Physical font outlines,
including the glyphs chosen by math shaping, are recorded at export, not
looked up on the playback computer. Raster images remain images. The outline
and internal links carry slide indices/targets. Slide transitions, event
frames and effects are data, not scripts. The standalone application directly
compiles the same event scheduler as the editor.

Qt Widgets/Gui/Svg supply native windows, paint composition and SVG rendering;
FreeType in the exporter supplies actual glyph outlines. The Player does not
link ATHENA, Intel runtimes, KDE, Qt Quick, Qt 3D or a browser engine.
For the HTTP transport, the editor uses libmicrohttpd. To avoid shipping its
GNUTLS stack on Windows, the Player uses upstream cpp-httplib v0.70.0
(MIT, single header, see vendor/cpp-httplib/LICENSE). It serves the editor's
original PWA assets and controller protocol, not a second phone client.
The build uses Go to compile the local certificate helper (standard library
only, BSD license). Both applications use its HTTPS listener and forward
requests to their respective HTTP servers on loopback.
The packaged Player does not require a Go installation.
ATHENA Player is GPL-3.0-or-later. Distributed Qt libraries retain their
upstream licensing; MinGW runtime libraries retain their runtime exceptions.

## Build

Build outside the main ATHENA CMake project. Linux:

```sh
cmake -G Ninja -S player -B build-player-linux -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=clang++
cmake --build build-player-linux
python3 player/package-linux.py build-player-linux/athena-player build-player-linux/ATHENA-Player-linux-x64.tar.gz
```

Cross-build on Linux, using a Windows x64 MinGW Qt SDK and matching Linux
host Qt tools (the host runs rcc). Adjust the host CMake path for your distro.

```sh
export ATHENA_WINDOWS_QT="$HOME/Qt"
cmake -G Ninja -S player -B build-player-windows -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_TOOLCHAIN_FILE=windows-x64.cmake -DQT_HOST_PATH=/usr \
  -DQt6_DIR="$ATHENA_WINDOWS_QT/lib/cmake/Qt6" \
  -DQt6CoreTools_DIR=/usr/lib64/cmake/Qt6CoreTools
cmake --build build-player-windows
python3 player/package-windows.py build-player-windows/athena-player.exe \
  "$ATHENA_WINDOWS_QT" build-player-windows/ATHENA-Player-windows-x64.zip
```

The packager uses llvm-readobj to check imported symbols against the bundled
DLLs, starting from the executable and the native platform plugin. It locates
winpthreads through the MinGW import library; specify `--runtime DIR` for a
nonstandard toolchain runtime directory. Unpack the whole directory before launch.
Neither Player build uses the host CPU as its instruction-set baseline.
The Linux archive includes Qt and its X11/Wayland platform plugins. Launch
`./athena-player` from the extracted directory. The system C/C++ runtime,
window system, and libraries used by the distribution's Qt must be compatible
with the build host. Windows links zlib statically; Linux uses system zlib.

On Linux the Player's CMake install includes the desktop entry, MIME definition
(`application/x-athena-atp`) and matching file icon. The portable archive
also carries these under `share/`; put its launcher on PATH when registering
the desktop entry. On Windows, extract to a permanent location and optionally
run `register-player.cmd` to associate .atp for your account. The icon is
embedded in the executable; launching the portable Player does not edit the registry.
