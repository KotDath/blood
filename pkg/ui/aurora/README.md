# Blood UI on Aurora OS

`counter.blood` calls the standard `ui.run` with its model, view and update.
The C host implements `ui.WindowHost` for standard windows, borrows each frame synchronously,
draws it with EGL / GLES 3.0 and waits for Wayland input or a monotonic
deadline. It follows [SaveGame's Aurora Godot port](https://github.com/savegame/godot/blob/4.7_auroraos/platform/linuxbsd/wayland/wayland_thread.cpp)
for maximized `wl_shell` windows. The compositor's surface extension and
`zwp_text_input_v2` are Wayland protocols. No Qt, QML, wgpu or Vulkan
runtime is required. HarfBuzz itself is written in C++.

## Standalone applications

From the repository root with Blood 0.0.22 on PATH and CMake 3.21+:

```sh
cp -r examples/aurora/hello ~/hello
blood run aurora.main -- "$HOME/hello" --host
blood run aurora.main -- examples/aurora/workout
blood run aurora.main -- examples/aurora/workout --arch aarch64
blood run aurora.main -- examples/aurora/hello --run
```

The fork's compiler also accepts the Aurora target from a trusted checkout.
Both shortcuts run the workspace's `aurora.main` package driver on the
host. To try them without replacing the installed compiler:

```sh
blood build --dev blood.drive.main -o /tmp/blood-aurora
/tmp/blood-aurora build --target aurora examples/aurora/hello
/tmp/blood-aurora build --target aurora examples/aurora/workout -- --arch aarch64
/tmp/blood-aurora run --target aurora examples/aurora/hello
/tmp/blood-aurora run --target aurora examples/aurora/files
/tmp/blood-aurora run --target aurora examples/aurora/workout -- --arch aarch64 --device tablet
```

`--install` submits the signed RPM to APM. `--run` also starts it via
RuntimeManager and verifies the running application ID. The default SSH
target is `defaultuser@localhost:2223` with the SDK emulator key. For
hardware, set up an SSH alias with user, port and identity, verify the host
key, and pass `--device ALIAS`. The driver checks the device architecture,
active version, APM registration and pending upgrade status. Close the app
before updating. Increment `release` when changing the app or backend:
an already installed version is reused. No process is forcibly stopped.

`blood run aurora.main -- --help` lists options. The Blood driver invokes
`cmake -DAPP=examples/aurora/workout -P pkg/ui/aurora/build.cmake` with
the selected settings. Use `--blood /absolute/path/to/blood` (CMake:
`-DBLOOD=...`) to select the compiler. Host mode
runs the Blood tests and headless CTest suite (dependencies below). The
RPM commands run Blood tests, build, sign and validate the regular package
in one invocation. Output: `$HOME/blood-apps/<arch>/` (`-DOUT=...`).
Run builds sequentially per output directory and architecture.

The RPM driver targets an x86_64 Linux host with Docker's default context,
`rsvg-convert`, Bison and m4.
It expects `aurora-devkit:local` (`-DDEVKIT=...`) with CMake, Ninja,
wayland-scanner, native SDK headers including libdbus-1, `/opt/cross` for ARM64, rpmbuild,
rpmsign-external and rpm-validator. Dependencies are downloaded on first
use (`-DDEPS=...` selects the archive cache). Only the offline signing
container mounts the SDK signing directory (`-DKEYS=...`, default
`~/AuroraOS/package-signing`). Use a trusted DevKit image.

Edit `app.json` (three-part lowercase ID, ASCII title, version, release),
`icon.svg` and the top-level Blood sources. The generated entry calls
`ui.aurora.run(width, height)` with logical dimensions. Declare any
required `Fs`, `Env`, `Clock` capabilities in `caps`. Set `swipe` to true
for inertial scrolling on lists and two-finger UI zoom (75–160%).
This delays taps until release and takes over vertical drags after eight
points. Leave it off for custom drag controls. The RPM template assumes
MIT-licensed application code. Aurora sandbox permissions default to empty.
Set `permissions` in `app.json` to an array of Aurora permission names
when needed. The driver joins names with semicolons in the desktop
entry. Blood capabilities such as `Fs` do not grant Aurora permissions.

On devices with known cutouts, set `insets` in `app.json`, e.g.
`"insets":[48,0,20,0]`. These are top, right, bottom and left physical
pixels in the unrotated surface. The viewport, display metrics, input
and IME caret rotate together. The keyboard and bottom inset overlap
instead of adding together. Omit for a full surface. This is a fixed
device profile; automatic cutout and status bar discovery is unavailable
through the emulator's advertised Wayland interfaces.

`examples/aurora/workout` uses the launcher name **Workout Native** and
stores `~/.local/share/ru.kotdath/workoutnative/workout.json` separately
from the older Qt app. It preserves the JSON format without importing
existing records. An unreadable file blocks edits; failed writes can be
retried from the app.

To package color emoji for text and `IconKind.Emoji`, pass `--emoji-font /path/to/NotoColorEmoji.ttf`
and `--emoji-license /path/to/OFL.txt` (CMake: `EMOJI_FONT` and `EMOJI_LICENSE`).
Use the bitmap CBDT/CBLC edition. Each icon must shape to one color glyph.
The host also checks `/usr/share/fonts/noto/NotoColorEmoji.ttf`. Inline
emoji use the same bitmap cache as icons. Each supported HarfBuzz cluster
occupies 1.2 em during measurement, wrapping and drawing. This covers
flags, skin tones, ZWJ sequences, common symbols and explicit emoji
presentation (U+FE0F) when they shape to one color glyph. U+FE0E selects
text presentation. Other clusters and runs without a bitmap font use
the normal monochrome font fallback. With `--emoji-font`, the scripted
test checks the width and pixels of `Я🔥🇷🇺👩🏽‍💻❤️Я`.

File icons distinguish documents and
folders. Common system symbols use Aurora theme masks; unsupported names
fall back to the shared Unicode mapping. The independent 32-entry icon
cache can be cleared with `Window.evict_icon("")`.

## Custom fragment materials

Put `materials.glsl` beside `app.json` and rebuild. The driver embeds the
file in the executable. Define one GLSL ES 3.00 function without a version
directive or `main`, for example:

```glsl
vec4 blood_material(uint slot, vec2 uv, vec2 size, vec4 fill) {
    if (slot != 1u) return fill;
    return fill * (0.5 + 0.5 * uv.x);
}
```

Set `material: 1u32` on a `ui.PaintRect` in a group. Slots 1–8 share this
function. `uv` runs from the top left (0,0) to the bottom right (1,1);
`size` is in points. Input and output are linear premultiplied RGBA.
The host applies borders, corner coverage and clipping. See the Workout
header for a complete example.

`Window.reload_shaders` accepts the same source as bytes (1–65536 bytes,
no NUL). Use only trusted application code: compilation is synchronous
on the rendering thread. A successful request means compilation was
attempted. Read `Window.shader_reload_status` for generation, success or
error, elapsed milliseconds and the compiler log. A failed replacement
leaves the previous program active. The initial default returns `fill`.
This API changes the quad material function only.

## Host tests

Use Blood 0.0.22, CMake 3.18+, Clang, wayland-scanner and development files
for EGL, GLES, Wayland client/EGL, xkbcommon, HarfBuzz, Fontconfig, libpng,
FreeType and libdbus-1. Install pkg-config and dbus-run-session for host tests.
The bundled `text-input-unstable-v2.xml` is the unmodified protocol from
Qt 6.10.3's Wayland protocol data, with its license in the XML. Override
`TEXT_PROTOCOL` only when testing another copy.

```sh
blood test pkg/ui/aurora/
src=$PWD/pkg/ui/aurora
TEXT_PROTOCOL=$src/text-input-unstable-v2.xml
out=$HOME/blood-gles-out
mkdir -p "$out"
cd "$out"
cmake -DTARGET_CPU=x64 -P "$src/core.cmake"
# Use the archive path printed above. Reconfigure after changing Blood code.
core=/absolute/path/to/counter-x64-HASH.a
cmake -S "$src" -B host -DCMAKE_C_COMPILER=clang \
  -DCORE_ARCHIVE="$core" -DTEXT_PROTOCOL="$TEXT_PROTOCOL"
cmake --build host -j4
(cd host && ctest --output-on-failure)
EGL_PLATFORM=surfaceless host/aurora-render-test --bench
```

`--bench` measures 500 batches of 256 plain quads per sample after warmup,
including a GPU synchronization per sample. It uses a 128×128 pbuffer.
On the tablet, run the signed application's `--wayland-bench` from a
developer shell with the same Wayland environment as `--wayland-test`.
It prints the current mode, transform, EGL buffer and scene size, measures
the 128×128 viewport and repeats with 32 batches per sample at native
buffer size. Times exclude rotation, swaps, compositor work, text and
application updates.
The `windows` test (`--windows` on a host, `--wayland-windows` on Aurora)
opens two surfaces, switches EGL targets, checks independent event queues,
closes the first, checks a PNG from the second and rejects stale handles
after reuse. The Wayland variant needs a running compositor.
`aurora-clipboard-test` covers four UTF-8 MIME spellings, partial reads,
the 1 MiB boundary, a stalled sender and truncated UTF-8.
`aurora-input-test` replays contact IDs in both release orders, coordinate
transforms, keyboard overlap changes, tap cancellation and fling decay.

For the upstream `pkg/ui/examples/smoke.blood` showcase, build a second
archive and select its exported entry. The example verifies text, strokes,
checkerboard and external BGRA pixels in Blood before presenting live frames.
The host test requires a successful readback and at least two live frames.

```sh
cmake -DTARGET_CPU=x64 -DAURORA_SHOWCASE=ON -P "$src/core.cmake"
core=/absolute/path/to/showcase-x64-HASH.a
cmake -S "$src" -B showcase -DCORE_ARCHIVE="$core" \
  -DAURORA_ENTRY=blood_aurora_showcase -DTEXT_PROTOCOL="$TEXT_PROTOCOL"
cmake --build showcase -j4
(cd showcase && ctest --output-on-failure)
```

In DevKit use the same archive and entry options with the target toolchain.
Run the resulting executable with `--wayland-test` on the emulator, or
without arguments for continuous rendering (Escape quits). `aurora-wake-test`
checks cross-thread posting, one-shot FD readiness, rearm and cancellation.

For an application with a `run() -> u8 needs { ui.WindowHost }` entry,
pass its Blood files as a semicolon-separated list, its qualified function
and a short name. The files are compiled with the dependencies of `ui.aurora`.
For example, the unmodified Motion Lab uses two sources:

```sh
cmake -DTARGET_CPU=x64 -DAURORA_NAME=motion -DAURORA_RUN=ui.motion_lab.run \
  "-DAURORA_SOURCE=$src/../examples/motion_lab.blood;$src/../examples/motion_lab_views.blood" \
  -P "$src/core.cmake"
core=/absolute/path/to/motion-x64-HASH.a
cmake -S "$src" -B motion -DCORE_ARCHIVE="$core" \
  -DAURORA_ENTRY=blood_aurora_motion -DTEXT_PROTOCOL="$TEXT_PROTOCOL"
cmake --build motion -j4
(cd motion && ctest --output-on-failure)
```

The Motion Lab test selects Segmented Pill, moves from All to Done and
checks the rendered start, intermediate and destination pixels. Use the
720×1600 emulator in portrait for `--wayland-test`. Its desktop layout is
scaled to fit; a phone application should design for the logical window width.

`core.cmake` strips desktop link directives in a temporary copy of the
workspace. The shared Linux text shaper enables its color path only for Aurora. The standalone GPU
test needs no Blood archive. It checks gradients, shadows, clipping,
alpha blending, a triangle, quadratic curve, arc and RGBA image lifecycle:

```sh
cc -std=gnu11 -Wall -Wextra -Werror "$src/gles.c" "$src/smoke.c" \
  -lEGL -lGLESv2 -lwayland-egl -lwayland-client -o ./gles
EGL_PLATFORM=surfaceless ./gles
# On an Aurora session with WAYLAND_DISPLAY set, use ./gles --wayland.
```

## Regular RPM

Generate icons with ImageMagick on the host. Mount the repository and
protocol read-only, and the output directory writable, in Aurora DevKit.
Use absolute paths valid inside the build environment for `src`, `core`,
`out` and `TEXT_PROTOCOL`. Use a separate build directory per architecture.

```sh
mkdir -p "$out/sdk-build"
for size in 86 108 128 172; do
  magick -background none -density 240 "$src/rpm/icon.svg" \
    -resize "${size}x${size}" "PNG32:$out/sdk-build/$size.png"
done
```

Inside DevKit, with the target compiler, `rpmbuild`, Meson, Ninja, Bison
and m4 available (set `-DMESON=/path/to/meson.py` for an unpacked Meson):

```sh
cmake -S "$src" -B "$out/sdk-build" -DAURORA_RPM=ON \
  -DCORE_ARCHIVE="$core" -DTEXT_PROTOCOL="$TEXT_PROTOCOL" -DCMAKE_BUILD_TYPE=Release
cmake --build "$out/sdk-build" --target rpm -j4
rpm="$out/sdk-build/rpm/RPMS/x86_64/ru.kotdath.bloodcounter-0.1-7.x86_64.rpm"
rpm-validator -p regular --color never "$rpm"
```

`regular` disallows direct system FreeType, HarfBuzz and xkbcommon dependencies.
CMake verifies and builds pinned static sources; for offline builds pass
`-DFONT_SOURCES=/path/to/archives` containing `freetype.tar.gz`,
`harfbuzz.tar.gz` and `xkb.tar.gz` matching the hashes in CMakeLists.txt. This software
includes portions of the FreeType Project (www.freetype.org). See the
packaged FTL.TXT, HarfBuzz.txt and xkbcommon.txt. The generic launcher type produces a
Silica recommendation from the validator.

For ARM64 generate the archive with `-DTARGET_CPU=arm64`, use `aarch64`
for the RPM directory and add these CMake arguments in DevKit:

```text
-DCMAKE_SYSTEM_NAME=Linux -DCMAKE_SYSTEM_PROCESSOR=aarch64
-DCMAKE_C_COMPILER=/opt/cross/bin/aarch64-meego-linux-gnu-gcc
-DCMAKE_CXX_COMPILER=/opt/cross/bin/aarch64-meego-linux-gnu-g++
-DCMAKE_SYSROOT=/opt/cross/aarch64-meego-linux-gnu/sys-root
-DCMAKE_FIND_ROOT_PATH_MODE_LIBRARY=ONLY -DCMAKE_FIND_ROOT_PATH_MODE_INCLUDE=ONLY
```

Sign separately with read-only SDK credentials:

```sh
rpmsign-external sign --key "$keys/regular_key.pem" --cert "$keys/regular_cert.pem" "$rpm"
rpm-validator -p regular --color never "$rpm"
```

Copy the signed x86_64 package to the emulator's Downloads directory.
In an unlocked user session:

```sh
rpm="$HOME/Downloads/ru.kotdath.bloodcounter-0.1-7.x86_64.rpm"
gdbus call --system --dest ru.omp.APM --object-path /ru/omp/APM \
  --method ru.omp.APM.Install "$rpm" '{}'
# After APM reports success:
XDG_RUNTIME_DIR=/run/user/$(id -u) WAYLAND_DISPLAY=../../display/wayland-0 \
  EGL_PLATFORM=wayland /usr/bin/ru.kotdath.bloodcounter --wayland-test
```

Both `--test` (Mesa surfaceless) and `--wayland-test` inject input and
check segment pixels, heading ink, field focus, UTF-8 commit and a timed
wakeup. Check the real seat separately: launch Blood Counter from the
menu, increment, enter a Cyrillic name, backspace, then reset. The name
should remain visible. With a physical keyboard, select the name with
Ctrl+A, copy with Ctrl+C, type a prefix and paste with Ctrl+V. Test
hide/restore through the app switcher before closing the card.
Aurora 5.2.1.200 x86_64 uses Mesa llvmpipe here.

## Scope

For another app, supply `CORE_ARCHIVE`, `AURORA_APP_ID` and `AURORA_ENTRY`.
The exported function takes `(width: f32, height: f32) -> u8` and calls
`ui.run` with a title. The supplied RPM metadata and scripted input target
the counter. Provide matching desktop and spec files for a different ID.

The host supports up to four standard maximized windows on the UI thread.
They share one Wayland connection, clipboard and EGL context. Each has
its own surface, renderer, text atlas and event queue. A blocking poll
in a multi-window runner wakes for work on any open window. The compositor
controls stacking and visibility. Two surfaces were tested on the emulator
and on KVADRA_T (Aurora 5.2.2.454, Mali-G610);
there is no desktop-style placement or panel support.

The host handles touch gestures or left mouse
button, wheel, hardware keys via the compositor's XKB map, key repeat
when the compositor advertises a positive rate, UTF-8 Wayland
clipboard (up to 1 MiB), system IME and hide/restore/close. Interactive scale uses
the short edge divided by 360, clamped to 1–3, times the user zoom.
Scale is reduced to fit larger requested logical sizes. Apps opening with
the supplied dimensions reflow on rotation. The first Wayland output's
normal and quarter-turn transforms drive layout, input and IME cursor
coordinates (requires compositor v2). As in the Aurora Godot GLES port,
the EGL window keeps its native dimensions. The shell receives the buffer
transform, while GLES rotates the scene into that window. For nonzero turns
the host reuses a texture-backed framebuffer and samples one texel per
output pixel. The `windows` test checks all four orientations with six
distinct pixels in a non-square image. Offscreen exports stay upright.
Until a shell configure event arrives,
the current output mode sizes the maximized surface. Some tablet compositors
never send an initial configure. The staged runner extends a 16 ms poll
to 500 ms when the scene has no pending work, animation or timer. Wayland,
event posts, FD watches, key repeat and scroll inertia can wake it earlier.
A docked bottom keyboard reduces
the logical viewport and visible display bounds. Floating panels and
system cutouts have no automatic insets. The scripted counter test uses 2 px/pt.

`View.text_field` keeps surrounding text private by default. For a public
field, `ui.FieldSpec { share_ime_context: true }` allows the system IME to
receive the focused field's UTF-8 value and directional selection. Never
enable this for secrets. `core.cmake` inserts the Aurora service and
presentation hook in the temporary Blood workspace. Keep `ime.blood` in
custom archives for grapheme counting. Context is cleared on blur and
omitted above 3900 bytes. Surrounding deletion accepts whole graphemes at
a collapsed caret when the input queue can hold the edit and commit.

The dark clear color matches Linux (`#161618`). The host queries the actual
EGL back buffer encoding. An unrotated sRGB window blends directly. Other
windows use an sRGB texture to retain dark shades during linear blending.
The final pass rotates the image and encodes RGB only for linear targets.
`--wayland-windows` checks the background, button blue, gray and half-white
over black at all four rotations before handing the frame to the compositor.
FreeType and HarfBuzz provide measurement and atlas rendering. The GLES
passes respect base/overlay draw bands: rounded fills, borders, gradients
and shadows, triangles, uploaded RGBA images, strokes, Unicode icon
fallbacks and text. Offscreen passes support top-down BGRA8 sRGB readback.
`Window.screenshot` converts premultiplied colors to straight alpha in
linear space and writes the latest offscreen frame to PNG. Call it
before the next onscreen present: EGL may discard pixels after swapping,
and the host avoids an extra full-frame copy during normal presentation.
External slots accept CPU uploads in RGBA or BGRA order with row padding.
Limits: 256 image slots, 64 external slots, 512 clips/runs/icons combined,
4096 glyphs per pass. Curved dash spacing uses the curve parameter and
rounded shadows use a distance approximation. Glass rims, glow and squircles
use fragment shaders. Frost samples a snapshot taken before the quad batch.
Clipboard persistence after the source exits depends on the compositor.
RPM builds advertise `CAP_HAPTICS` when NGF owns its system bus name.
Alignment, level change and generic feedback use the system drag-boundary,
weak press and press events. Success indicates NGF accepted the event;
the profile and device determine whether the user feels it.

### System dialogs and surface effects

`core.cmake` adds Aurora-only methods to the staged `ui.WindowHost`.
See `examples/aurora/files` for the event loop and error handling.

* `aurora_primary()` returns the primary window handle for `ui.run` or 0
  when closed. Blood Files uses it for the **Test vibration** button.
* `aurora_dialog(op, mut out)` requests an XDG FileChooser dialog: 0 opens
  a file, 1 selects a directory and 2 selects a save destination. No file
  is written. Only one request per UI thread may be active. A result of
  -2 means pending: use `Cmds.after` to poll with op 3 and a 4096-byte
  buffer. Positive results count UTF-8 bytes of a single local path.
  Zero means cancelled; -1 means unavailable or invalid. Op 4 cancels
  the current request. The initial D-Bus call waits up to 1500 ms for
  acknowledgement; user interaction is asynchronous. The `dialogs` test
  uses a private session bus and a simulated portal.
* `aurora_share(name, text)` asks the Aurora system share sheet to share
  nonempty UTF-8 text up to 1 MiB. It sends a copy and a leaf name, so
  the recipient needs no access to the original path. Call only on explicit
  user action. A return value of 1 acknowledges the D-Bus request; the
  system handles cancellation, available targets and delivery.
* `aurora_effects(host, opacity_milli, radius_pt)` sets whole-window alpha
  (0–1000) and rounded corners (0–512 logical points). Host 0 addresses
  the primary window. Restore defaults with `(0, 1000, 0)`. GLES applies
  premultiplied coverage in one pass. The compositor chooses what shows
  through the surface; a maximized window may have a black background.
  This does not blur other applications. The input region stays rectangular.

`Window.set_visible` requests raise/lower through `qt_extended_surface`;
`Window.set_window_level` requests normal or floating stacking. Compositor
policy determines whether those requests take effect. Lowering a surface
does not guarantee it becomes hidden.

The 5.2.1.200 emulator exposes neither an AT-SPI bus nor an XDG desktop
FileChooser portal. On KVADRA_T (5.2.2.454) the desktop portal also
returns `ServiceUnknown` outside the sandbox. The Documents portal alone
cannot show a picker. Directory permissions only change filesystem access.
`examples/aurora/files` demonstrates an in-app Blood picker for files and
directories. It requests `"permissions":["Documents","Downloads"]` to
let users browse those two directories when FileChooser is unavailable.
**Choose folder** and **Choose save location** list directories only.
**Save here** selects the destination directory without writing a file.
**Browse app files** opens private storage, where the example creates `Notes`.
It lists 50 entries per page and skips hidden entries, links and special
files. The regular SDK validator rejects `Sharing` as a desktop permission,
so the example omits that permission. Use **Share sample text** to test the
sheet without selecting a file. The root limits UI navigation only;
use the OS sandbox to enforce access and handle errors when opening a
selected path, which can change after enumeration.
Aurora's documented [Pickers](https://developer.auroraos.ru/doc/5.2.0/software_development/reference/interface_and_interaction/pickers)
and [SafeZoneRect](https://developer.auroraos.ru/doc/5.2.0/software_development/guides/qml/screen_insets)
interfaces require Silica/QML. Keep accessibility disabled until there is
a supported service for registering the accessible tree and its events.
The ABI also includes optional operations that return unsupported, including
native window glass, accessibility, global hotkeys and elevated system levels.
