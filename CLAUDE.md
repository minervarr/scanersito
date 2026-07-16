# scanersito — Micro-Market Inventory & Point-of-Sale

## What this project is

A barcode-scanner-driven inventory and sales system for a **micro-market**
(smaller than a mini-market — a very small shop). It starts as a simple
prototype and grows deliberately. Read this file before making architectural
decisions; it captures the owner's long-term vision so future work stays on
track.

## Current state (as of 2026-07)

Phase 1 (core + CLI) and Phase 2a (client-server) are implemented. See
`ROADMAP.md` for the living TODO list — keep it updated in the same commits
that complete its items.

Phase 2a highlights: `core::Backend` seam (LocalBackend / net::RemoteBackend),
`scanersito serve` (HTTP+JSON LAN API, device-token auth, port 7350),
`scanersito connect <url>`, client-side Cart with atomic record_sale, UUIDs
on all sync-relevant tables (migration v2). Clients need the server; offline
queue+sync is Phase 2b.

Phase 1 highlights:
- Monorepo: `core/` (Money, domain entities, db driver interface + SQLite
  backend + migrator, repositories, services), `scanner/` (Zebra LS2208 raw
  USB via libusb — VID 0x05E0 PID 0x1300, OPOS mode + libusbK/Zadig, NOT a
  HID keyboard), `cli/` (the `scanersito` executable), `tests/` (stdlib
  harness, in-memory SQLite), `third_party/sqlite3/` (vendored amalgamation).
- Working CLI: `sell`, `intake`, `product`, `price set`, `stock
  [--negative]`, `report today`, `listen`, `parse`. `--keyboard` works
  without hardware. Schema v1 as designed (ledger, price history, snapshots,
  devices, payment methods). See the plan in
  `docs/superpowers/specs/` / `~/.claude/plans/` history.
- Not yet: GUI, MCP, client-server split, PostgreSQL backend.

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
5. **Platform isolation (updated 2026-07, owner's decision):** ~95% of code
   must be platform-agnostic. All platforms are EQUAL PEERS under a root
   `platform/` folder — `platform/windows/`, `platform/linux/`,
   `platform/android/` — each holding that platform's build entry (and, for
   Android, the whole self-contained app host project). Build outputs land in
   `build/<platform>/`. Never put platform-named files/scripts at the repo
   root; no platform is "the" project. Small OS quirks inside an otherwise
   portable component still go in an `os/` subfolder there (e.g.
   `cli/src/os/console.cpp`), selected by the build system.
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
- Language: C++17, CMake ≥ 3.24, dependencies via FetchContent or vendored
  single headers in `third_party/`.
- **Builds:** every platform builds from `platform/<name>/` into
  `build/<name>/`. No build scripts at the repo root — no platform is "the"
  project. `platform/android/` is the phone client's self-contained Gradle
  project.
- Design docs live in `docs/superpowers/specs/`.
