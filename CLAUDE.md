# scanersito — Micro-Market Inventory & Point-of-Sale

## What this project is

A barcode-scanner-driven inventory and sales system for a **micro-market**
(smaller than a mini-market — a very small shop). It starts as a simple
prototype and grows deliberately. Read this file before making architectural
decisions; it captures the owner's long-term vision so future work stays on
track.

## Current state (as of 2026-07)

A single-file C++17 CLI (`main.cpp` + `barcode.hpp`) that:
- Talks raw USB to a **Zebra LS2208** scanner (VID 0x05E0, PID 0x1300) via
  libusb-1.0. The scanner is in "IBM Hand-held USB with Full Disable" (OPOS)
  mode, rebound to the libusbK driver with Zadig — it is NOT a HID keyboard.
- Decodes EAN/UPC barcodes offline (`barcode.hpp`: symbology, GS1 country,
  check digit) and prints them. No database, no inventory, no UI yet.
- Builds with CMake (libusb fetched via FetchContent from libusb-cmake).
  Windows-only today (`build.bat` / `build_msvc.ps1`).

## Product vision

### The workflow
Scanning a product at a sale point **sells it**: the item appears on screen
with its name, size/variant (e.g. Coca-Cola 350 ml vs 1 L), quantity, and
price; a running **total** shows at the bottom; on sale confirmation the
product's stock **decreases** in the database. Registering incoming stock
(new purchases from suppliers) **increases** it.

### Client–server architecture (future)
- A **self-hosted server** owns the database and the business rules.
- Multiple **clients** connect to it. Each client is *configured with a role*:
  - **Sale point** — scans to sell, decrements stock.
  - **Register / intake** — scans to add incoming products to inventory.
- Clients can run on different platforms — a Windows PC, Linux, or even an
  Android phone with a barcode scanner attached.
- The current app evolves into the first client (and initially may embed the
  server/database locally).

### Dual-display UI (future GUI phase)
One sale-point machine drives **two windows** (think two monitors):
- **Salesman screen** — the sale item list *plus* actions (confirm/cancel the
  sale, corrections, whatever the salesman needs).
- **Client-facing screen** — the same item list, read-only: what am I buying,
  which variant/size, how many, at what price, and the total at the bottom.

Design rule: it is ONE list model/component rendered two ways — never two
separately-maintained lists.

## Architectural directives (agreed, do not drift)

1. **Monorepo separated by concern.** Root is named after the product, not
   the tech stack:
   - `core/` — pure business logic, inventory/sales rules, database layer,
     barcode decoding, scanner protocol. **Zero UI dependencies.** This is
     the code shared across every platform and interface.
   - `cli/` — command-line interface wrapper (terminal I/O, arg parsing).
   - `gui/` — graphical interface wrapper (later).
   - `mcp/` — MCP server/integration wrapper (later).
   - `framework/` — the custom Vulkan UI engine source, if built in tandem.
2. **GUI technology:** the Vulkan GUI library at
   https://github.com/minervarr/Vk_Canvas_Lb_LAW will be added as a **git
   submodule** and used for the custom, GPU-accelerated UI. GUI work is a
   later phase — do not start it while CLI/database work is unfinished.
3. **Database:** start with **SQLite3** behind an ORM/abstraction layer
   chosen so the schema and queries port to **PostgreSQL** later with minimal
   changes. Never write SQLite-only SQL directly into business logic.
4. **Manifest rule:** folder names describe *code architecture*; project
   metadata (architecture type, active interfaces, platforms, UI framework
   version) lives in a root-level manifest file (`manifest.json`/`.toml`) —
   never encoded in folder names.
5. **Platform isolation:** ~95% of code must be platform-agnostic. The
   OS-specific 5% (system tray, native dialogs, USB driver quirks) goes in an
   `os/` subfolder *inside* the component that needs it (e.g.
   `gui/src/os/windows.*`), selected by the build system. No root-level
   `platforms/` folder.
6. **No demo copy-paste:** from third-party demos, take build configs,
   dependency manifests, and library init code only; write actual UI
   components and business logic from scratch.
7. **Phasing:**
   - Phase 1 — `core/` + `cli/`: database, inventory/sales logic, terminal
     interface. **← current focus**
   - Phase 2 — `framework/`: the custom Vulkan UI engine.
   - Phase 3 — `gui/` + `mcp/` wrapping the same core. Client–server split.

## Conventions

- **Git:** ALWAYS use the wrapper for commits/pushes:
  `C:\Users\incxiuefb\Documents\Files\scanersito\git_wrapper.exe`
  (invoke it in place of `git` for `commit`/`push`).
- Language: C++17, CMake ≥ 3.24, dependencies via FetchContent.
- Design docs live in `docs/superpowers/specs/`.
