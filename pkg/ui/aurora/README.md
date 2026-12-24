# Blood UI on Aurora OS

`counter.blood` calls the standard `ui.run` with its model, view and update.
The C host implements the single-window subset of `ui.WindowHost`, borrows each frame synchronously,
draws it with EGL / GLES 3.0 and waits for Wayland input or a monotonic
deadline. It follows [SaveGame's Aurora Godot port](https://github.com/savegame/godot/blob/4.7_auroraos/platform/linuxbsd/wayland/wayland_thread.cpp)
for maximized `wl_shell` windows. The compositor's surface extension and
`zwp_text_input_v2` are Wayland protocols. No Qt, QML, wgpu or Vulkan
runtime is required. HarfBuzz itself is written in C++.

## Host tests

Use Blood 0.0.22, CMake 3.18+, Clang, wayland-scanner and development files
for EGL, GLES, Wayland client/EGL, xkbcommon, HarfBuzz, Fontconfig and FreeType. Set
`TEXT_PROTOCOL` to an absolute path to `text-input-unstable-v2.xml` (for
example from the QtWayland protocol data or Godot's Aurora port).

```sh
blood test pkg/ui/aurora/
src=$PWD/pkg/ui/aurora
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
```

`core.cmake` strips desktop link directives in a temporary copy of the
workspace. The original Linux backend is untouched. The standalone GPU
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
rpm=$(echo "$out"/sdk-build/rpm/RPMS/x86_64/ru.kotdath.bloodcounter-0*.rpm)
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
rpm="$HOME/Downloads/ru.kotdath.bloodcounter-0.1-4.x86_64.rpm"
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

The host handles one maximized window, one touch contact or left mouse
button, wheel, hardware keys via the compositor's XKB map, UTF-8 Wayland
clipboard (up to 1 MiB), system IME and hide/restore/close. Interactive scale uses
the short edge divided by 360, clamped to 1–3, times the user zoom.
Scripted tests use 2 px/pt. The IME cursor ABI carries selection offsets
without surrounding text; predictive replacement is limited.

FreeType and HarfBuzz provide measurement and atlas rendering. The GLES
passes respect base/overlay draw bands: rounded fills, borders, gradients
and shadows, triangles, uploaded RGBA images, strokes, Unicode icon
fallbacks and text. Limits: 256 image slots, 512 clips/runs/icons combined,
4096 glyphs per pass. Curved dash spacing uses the curve parameter and
rounded shadows use a distance approximation. Glass, frost, custom materials,
external textures, hardware key repeat, accessibility and desktop
multi-window services remain unsupported.
