# Aurora OS: experimental GLES 3.0 quad renderer

`gles.c` consumes the generated `QuadInst` ABI from `ui.engine` as instanced
vertex attributes. The caller supplies a current ES 3 context, viewport and
draw order. Use a linear framebuffer with depth, culling and scissor disabled.
The pass changes GL program, VAO, array buffer and blending state.

Supported: plain solid fills, four corner radii, inline rectangular clips,
point-to-pixel scale and premultiplied alpha. Nonzero kind, flags, border
or shadow reject the batch. The smoke executable supplies its own fixtures.
There is no `ui.run` integration, text, input or application packaging yet.
The Linux wgpu host is unchanged.

## Run from the repository root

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
