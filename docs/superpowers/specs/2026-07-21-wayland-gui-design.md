# Wayland backend + Linux dual-display GUI — design

Date: 2026-07-21. Approved in brainstorming; implementation plan lives in
`~/.claude/plans/plan-it-do-the-purring-rivest.md`.

## Goal

Make the Phase-3 dual-display GUI (`gui/`) fully usable on Linux/Wayland,
with the same philosophy as the Windows build: raw platform protocol, no
toolkits. Dev/target machine today: Sway (wlroots), radv, Wayland-native.

## Principles (agreed)

- **Raw protocol only.** libwayland-client + libxkbcommon + Vulkan — the
  Wayland equivalents of `user32.dll`. No GTK/Qt/GLFW/SDL/libdecor.
  libwayland-client is wire-protocol marshalling, not a toolkit; xkbcommon is
  the keymap interpreter Windows hid inside `TranslateMessage`.
- **Skeleton + skins.** One portable app core; per-platform code squeezed to
  the minimum. The reusable Wayland machinery lives in the vk_canvas engine
  (`platform/linux/`) so every future engine consumer gets it nearly free.
- **Kiosk = fullscreen toplevels.** The GUI is borderless (WS_POPUP on
  Windows); on Wayland that maps to `xdg_toplevel_set_fullscreen`, which
  sidesteps client-side decorations entirely (wlroots draws none).

## Part 1 — engine (`framework/vk_canvas/platform/linux/`)

Replaces the README-only stub with the backend it promised:

- `wayland_platform.hh/cc` — the `platform.hh` seams:
  `FileAssetReader` (exe-dir/assets via `/proc/self/exe`),
  `WaylandSurfaceProvider` (`vkCreateWaylandSurfaceKHR`, extent = last
  xdg-configure size), `EventFdFrameWaker` (eventfd polled by the pump).
- `wayland_display.hh/cc` — one connection: registry (compositor,
  `xdg_wm_base` ping/pong, seat, outputs), the poll-based `dispatch(timeout)`
  pump (= `MsgWaitForMultipleObjects`), and seat input translated into the
  engine's `InputSink` (pointer enter/leave/motion/button/axis; keyboard via
  xkbcommon with client-side repeat from a timerfd; per-surface focus
  tracking so hosts can filter input per window).
- `wayland_window.hh/cc` — one xdg toplevel: create → commit → wait for the
  first configure (a Wayland window has no size until then; the Renderer is
  constructed only after), `set_fullscreen(output)`, resize/close flags.
- `core/keys.hh` — the key-code unification `input.hh` deferred "until a
  second platform needs it": named constants numerically equal to Win32 VK
  values; win32 passes through unchanged, Wayland maps xkb keysyms into the
  same space, consumers use the names.
- `platform/linux/CMakeLists.txt` — static lib `vk_canvas_wayland`
  (sources + xdg-shell glue generated at build time by `wayland-scanner`
  from the system `wayland-protocols` XML).

## Part 2 — scanersito `gui/` split

- `gui/src/host.hh` — the skin interface (`AppHost`): init/salesman/customer
  renderers, `show_customer`, `pump(timeout, FrameInput&)`, `quit_requested`,
  `beep`. Each `gui/src/os/*_host.cc` defines `make_host()`.
- `gui/src/gui_main.cc` — becomes the portable skeleton: flags, backend
  selection, `--selftest`, fonts, and the whole frame loop, using engine
  `keys.hh` constants instead of `VK_*`.
- `gui/src/os/win32_host.cc` — the current Win32 code, moved verbatim.
- `gui/src/os/wayland_host.cc` — salesman fullscreen on output[0], customer
  on output[1] when present (single output: two tiled windows — native Sway
  behavior). Input filtered to the salesman surface; Wayland clients cannot
  grab focus (no `SetForegroundWindow`) — if the user focuses the mirror,
  keys are ignored until refocus. Beep = terminal bell for now.
- Build: root `SCANERSITO_GUI` option (ON where buildable; a Pi server build
  without slangc still configures), per-OS `gui/CMakeLists.txt` branches,
  `scripts/linux/build.sh` autodetects slangc (`/opt/shader-slang-bin` et
  al.), udev rule for the Zebra scanner (VID 05E0) under `scripts/linux/`.

## Verification

Build via `scripts/linux/build.sh`; the 140-test suite stays green;
`scanersito_gui --selftest` passes on Linux (CI-able); manual acceptance on
Sway: keyboard sale flow, customer-display toggle, GRACIAS fade, ESC/SALIR
exit, clean close from the compositor, tiling resizes without corruption.
Windows host needs one rebuild on the Windows PC (not buildable here).

## Non-goals

No decorations/libdecor, no X11 path, no engine Linux demo app, spike stays
Windows-only.
