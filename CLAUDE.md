# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

# scanersito — Micro-Market Inventory & Point-of-Sale

A barcode-scanner-driven inventory and sales system for a **micro-market**
(smaller than a mini-market — a very small shop). Read this file before making
architectural decisions; it captures the owner's long-term vision so future
work stays on track. `ROADMAP.md` is the living TODO list — check items off
**in the same commit** that completes them.

## Build & test commands

```
scripts\windows\build.bat                    # desktop: MSVC+Ninja -> build\windows\
scripts/linux/build.sh                       # desktop: gcc -> build/linux/ (CLI+server+tests+GUI;
                                             #   GUI needs slangc — autodetected, else skipped)
platform\android\build_android.bat [install|release]  # APK -> build\android\ (+ adb install)

build\windows\tests\scanersito_tests.exe      # the whole test suite (fast, in-memory SQLite)
```

- First-time checkout: `git submodule update --init --recursive` (vk_canvas
  engine + libusb). All deps are submodules or vendored — builds are offline.
- There is no test filter; the suite runs everything (~seconds). Tests
  self-register via the `TEST(name)` macro in `tests/harness.hpp` (stdlib-only
  harness, no framework). Protocol tests spin a real `ApiServer` on an
  ephemeral port — real HTTP, no mocks.
- Android needs: JDK 21, Android SDK, NDK 29.0.14206865, CMake, `slangc` from
  the Vulkan SDK (env vars already set on the dev PC). No Android Studio.
- Run the system locally: `scanersito.exe serve` in one terminal (DB file =
  CWD or `--db <path>`), then `scanersito.exe connect http://127.0.0.1:7350
  --name caja-2 --role sale_point` + `sell --keyboard` in another.

## Git convention (mandatory)

ALWAYS commit through the wrapper at the repo root, from the repo root:

```
.\git_wrapper.exe commit 'single-quoted message'
```

- The message is **positional** — no `-m` (a literal `-m` ends up in the
  message). Always single-quote it: unquoted `;` truncates, `()` breaks
  PowerShell parsing.
- It **stages EVERYTHING** (`==> staging all changes`) — make sure the working
  tree contains only what should be committed (check `git status` first;
  .gitignore covers `build/`, generated Android assets, `*.db`).
- It commits as `nava <nava@noreply.com>`. Fix a bad message with plain
  `git commit --amend -m` (preserves that author).

## Current state (as of 2026-07)

Implemented: Phase 1 (core + CLI), Phase 2a (client-server), Phase 2c
(Android client with sale + intake modes, raw-USB scanner), v0.3.0 hardening
(cost per intake, edit/retire, adjust, local-time reports, backups, per-user
DB location), and Phase 3 v0.4.0: the dual-display GUI (`gui/` —
SaleController pure logic + two windows rendering it; sale point only,
intake stays on phone/CLI). The GUI runs on Windows (raw Win32) AND
Linux/Wayland (raw wayland-client+xkbcommon via the engine's
`platform/linux/` backend): `gui/src/gui_main.cc` is the portable skeleton,
per-OS skins live in `gui/src/os/*_host.cc` behind `gui/src/host.hh`.
Pending: offline sync (2b), PostgreSQL, MCP — see `ROADMAP.md`.

## Architecture — the big picture

One platform-agnostic core; every UI is a thin client of the same seam.

- **`core::Backend` (core/include/core/backend.hpp) is THE seam.** Clients
  (CLI, Android app, future GUI) talk only to it. Two implementations:
  `LocalBackend` (direct DB) and `net::RemoteBackend` (HTTP to a
  `scanersito serve` host). A client cannot tell which it's on. New client
  features usually mean: extend `Backend`, implement in both, expose a route.
- **Client-side cart, atomic submit.** The sale being built lives in
  `core::Cart` (pure logic, no I/O) on the client; `done` submits everything
  as ONE `record_sale` call → one DB transaction (sale + items + ledger +
  caches). There is no server-side "open sale" state to leak.
- **Stock is an immutable ledger.** Every change is a `stock_movements` row;
  `products.stock_cached` is a cache updated in the same transaction. Stock
  may go negative by design (warn-but-allow at the sale). Sale items snapshot
  name and unit price — receipts never change retroactively.
- **Money is exact.** `core::Money` = int64 minor units (céntimos) + currency
  (PEN default). SQLite stores INTEGER minor units. Floats never touch money.
- **Database access:** own thin driver interface
  (`core/db/database.hpp`: Connection/Statement/RAII Transaction) with a
  SQLite backend — the ONLY file that includes sqlite3.h is
  `core/src/db/sqlite/sqlite_database.cpp`. Standard SQL only, so a
  PostgreSQL backend later is one new file. **Repositories never BEGIN
  transactions — services own them** (SQLite can't nest).
- **Migrations are append-only** (`core/src/db/migrations.cpp`): never edit a
  shipped migration; add a new versioned entry (optional C++ `post` hook for
  data backfills). v2 added UUIDs everywhere sync-relevant — integer PKs are
  local, UUIDs are the cross-device identity for the future offline sync.
- **Wire format lives in ONE place:** `net/include/net/protocol.hpp` maps
  core types <-> JSON for both `ApiServer` and `RemoteBackend`. Auth =
  per-device token (`X-Device-Token`), issued at `/api/devices/register`.
  `net/` is the only component allowed to include httplib/nlohmann-json.
- **Bulk editing is a spreadsheet, not a screen:** `core/csv_catalog` exports
  the catalog to CSV and re-imports edits — every import row goes through
  `Backend` (works local AND remote; stock changes stay ledger movements),
  so LibreOffice/Excel is the data-entry surface with no new UI. The CLI
  `wedge` command types raw-USB scans into any focused app (SendInput) so the
  OPOS-mode scanner can feed a spreadsheet too.
- **Scanner:** Zebra LS2208 in IBM Hand-held (OPOS) mode — NOT a HID
  keyboard. `scanner/` drives it via libusb on every platform: desktop opens
  by VID/PID (Windows needs the libusbK driver via Zadig); Android wraps a
  file descriptor from the Java USB service (`UsbScanner::open_fd` +
  `platform/android/src/usb_host.cc` JNI bridge; kernel driver auto-detach
  is required or claim returns BUSY).
- **Android app** (`platform/android/`): pure C++ NativeActivity (zero Java)
  on the vk_canvas engine; screens/input in `src/app.cc`. Fonts: NewCM Sans
  from repo-level `assets/fonts/`, two faces packed into the APK by a Gradle
  copy task; MSDF atlas baked on-device at first launch and cached.
  **Engine gotcha:** consumers that call `Renderer::initMsdf` must compile
  `msdf_vert`/`msdf_frag` in their own `vce_compile_slang()` list (the
  engine's demo doesn't) or all text silently disappears.
- **TDD is the norm here:** tests first, watch them fail, then implement.
  The suite covers money/db/migrations/repos/services/cart/backend/protocol.

## Product vision

### The workflow
Scanning a product at a sale point **sells it**: the item appears on screen
with its name, size/variant (e.g. Coca-Cola 350 ml vs 1 L), quantity, and
price; a running **total** shows at the bottom; on sale confirmation the
product's stock **decreases** in the database. Registering incoming stock
**increases** it — the phone's INGRESO mode builds the catalog on the fly
(scan unknown → register name/price → stock it).

### Client–server
- A **self-hosted server** owns the database and business rules (today:
  `scanersito serve` on the shop PC; later a dedicated machine — moving is
  just copying the DB file and re-pointing clients).
- Clients are role-configured (**sale point** / **register/intake**) and run
  anywhere: Windows/Linux PC, Android phone with the scanner attached.
- Offline LAN (router without internet); device tokens are the auth wall.

### Dual-display UI (Phase 3)
One sale-point PC drives **two windows**: salesman screen (item list + 
confirm/cancel/corrections) and client-facing screen (same list, read-only,
with the total). Design rule: ONE list model rendered two ways — never two
separately-maintained lists.

## Architectural directives (agreed, do not drift)

1. **Monorepo separated by concern**, root named after the product:
   `core/` (business logic — zero UI deps), `net/` (LAN API), `scanner/`
   (hardware I/O), `cli/`, `platform/` (per-platform build systems that need
   more than a compiler — currently just `android/`, with its Gradle
   project), `scripts/` (thin build entry points for platforms that only
   need cmake+ninja+a compiler — `windows/`, `linux/`), `framework/`
   (Vulkan engine submodule), `gui/` + `mcp/` (later).
2. **GUI technology:** the vk_canvas engine (submodule at
   `framework/vk_canvas`, github.com/minervarr/Vk_Canvas_Lb_LAW) for all
   GPU-accelerated UI. The Android client already consumes it.
3. **Database:** SQLite3 behind the driver abstraction, portable to
   PostgreSQL. Never write SQLite-only SQL in business logic.
4. **Manifest rule:** folder names describe *code architecture*; project
   metadata lives in root `manifest.json` — never encoded in folder names.
5. **Platform isolation:** ~95% of code platform-agnostic. All platforms are
   EQUAL PEERS, each with its own build entry (`platform/android/` or
   `scripts/<windows|linux>/`) outputting to `build/<platform>/`. Never put
   platform-named files at the repo root; no platform is "the" project.
   Small OS quirks inside an otherwise portable component go in an `os/`
   subfolder there (e.g. `cli/src/os/console.cpp`).
6. **No demo copy-paste:** from third-party demos take build configs and
   library init code only; write UI components and business logic from
   scratch. (The Android host reuses the engine's platform seam files from
   the submodule — that's init code, allowed.)
7. **Phasing (reprioritized 2026-07):** 1 core+CLI ✅ → 2a client-server ✅ →
   2c Android client ✅ → 2b offline queue+sync (UUID groundwork done) →
   3 dual-display GUI + `mcp/` → PostgreSQL/ecosystem.

## Conventions

- C++17, CMake ≥ 3.24. Dependencies: git submodules (`framework/vk_canvas`,
  `third_party/libusb`) or vendored single files (`third_party/sqlite3`,
  `httplib`, `nlohmann/json`). No package managers.
- Shared assets (fonts) live in repo-root `assets/`; platforms pack what they
  need at build time (generated copies are gitignored).
- UI text shown to the shop staff is Spanish; code/comments are English.
- Design docs live in `docs/superpowers/specs/`; plans in `~/.claude/plans/`.
