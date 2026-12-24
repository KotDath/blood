# Aurora OS: experimental GLES 3.0 quad renderer

`gles.c` consumes the generated `QuadInst` ABI from `ui.engine` as instanced
vertex attributes. The caller supplies a current ES 3 context, viewport and
draw order. Use a linear framebuffer with depth, culling and scissor disabled.
The pass changes GL program, VAO, array buffer and blending state.

Supported: plain solid fills, four corner radii, inline rectangular clips,
point-to-pixel scale and premultiplied alpha. Nonzero kind, flags, border
or shadow reject the batch. The Linux wgpu host is unchanged.

## Blood counter

`counter.blood` runs a retained `ui.Scene` with a headless `ui.Window` for
frame encoding. The synchronous C host renders its borrowed quad slice and
returns the next input event. A single contact or left mouse button drives
`on_click`; tapping plus advances the seven-segment digit modulo ten.
The demo assumes two pixels per point. It has no font rendering, keyboard,
generic `ui.run` adapter, animation timer, or RPM packaging yet.

With Blood 0.0.22 and CMake 3.18+, start in the repository root:

```sh
blood test pkg/ui/aurora/
src=$PWD/pkg/ui/aurora
mkdir -p "$HOME/blood-gles-out"
cd "$HOME/blood-gles-out"
cmake -DTARGET_CPU=x64 -P "$src/core.cmake"
```

Use `arm64` for AArch64. The script stages the Blood sources with desktop
link directives omitted from the copied UI manifest. It prints an archive
path containing the content hash. Set `archive` to that exact path. Use
the matching Aurora SDK build shell with `src` and `archive` available on
the shared filesystem, or the Linux host compiler for the local test:

```sh
cc -std=gnu11 -Wall -Wextra -Werror -DAURORA_COUNTER \
  "$src/gles.c" "$src/input.c" "$src/smoke.c" "$archive" \
  -lEGL -lGLESv2 -lwayland-egl -lwayland-client -lm -pthread -o blood-counter
EGL_PLATFORM=surfaceless ./blood-counter --test
```

Copy the target executable to `/tmp/blood-counter` on Aurora. Run in an
unlocked user session. Omit `--wayland-test` to interact until interrupted.

```sh
XDG_RUNTIME_DIR=/run/user/$(id -u) WAYLAND_DISPLAY=../../display/wayland-0 \
  EGL_PLATFORM=wayland /tmp/blood-counter --wayland-test
```

Both automated modes inject down/up events into the host queue and check
segment pixels before and after the click. Test the Wayland seat separately
by tapping the button in interactive mode.

## Standalone renderer test from the repository root

Install development headers for EGL, GLES, wayland-client and wayland-egl.
With Mesa on Linux:

```sh
cc -std=gnu11 -Wall -Wextra -Werror pkg/ui/aurora/gles.c pkg/ui/aurora/smoke.c \
  -lEGL -lGLESv2 -lwayland-egl -lwayland-client -o /tmp/blood-aurora-gles
EGL_PLATFORM=surfaceless /tmp/blood-aurora-gles
```

In an Aurora SDK build shell run the same compile command with the target
compiler and a shared output path. Copy the executable to `/tmp/blood-aurora-gles`
on the emulator. As the logged-in user in an unlocked session:

```sh
XDG_RUNTIME_DIR=/run/user/$(id -u) WAYLAND_DISPLAY=../../display/wayland-0 \
  EGL_PLATFORM=wayland /tmp/blood-aurora-gles --wayland
```

The window path uses `wl_shell_surface_set_maximized` and handles configure
events, as in [SaveGame's Aurora port of Godot](https://github.com/savegame/godot/blob/4.7_auroraos/platform/linuxbsd/wayland/wayland_thread.cpp).
It requires `wl_shell`, which many desktop compositors omit. The test checks
five framebuffer pixels before each swap and exits after three frames.
`PASS` covers GPU readback, not compositor output or hardware acceleration.
