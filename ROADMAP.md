# scanersito — Roadmap & Progress

Living TODO list. Rules for maintaining it (humans and AI assistants):
- Check items off (`[x]`) in the same commit that completes them.
- Add newly-discovered tasks where they belong; never delete history.
- Keep entries short — details live in design docs / commit messages.
- `CLAUDE.md` holds the vision and architecture rules; this file only tracks
  what is done and what is next.

## Phase 1 — Core + CLI ✅ (2026-07)

- [x] Monorepo restructure: `core/`, `scanner/`, `cli/`, `tests/`, vendored sqlite3
- [x] Money type (exact int64 minor units, PEN default), domain entities
- [x] DB driver interface + SQLite backend + RAII transactions
- [x] Schema v1 migration (ledger, price history, snapshots, devices, payment methods)
- [x] Repositories: products/barcodes/prices, sales, stock ledger, devices, config
- [x] Services: catalog, inventory, sales (transactional completion, warn-but-allow stock)
- [x] CLI: `sell`, `intake`, `product`, `price set`, `stock [--negative]`,
      `report today`, `listen`, `parse`; `--keyboard` mode; scanner+stdin input queue
- [x] Test suite: 49 tests green (stdlib harness, in-memory SQLite)
- [ ] Hardware test of `sell`/`intake` with the real LS2208 (user-run)

## Phase 1.5 — Hardening ✅ shipped as v0.3.0 (2026-07-16)

- [x] `git_wrapper.exe` stays tracked (owner's decision, 2026-07-16)
- [x] `report [today|YYYY-MM-DD]` with LOCAL-time day boundaries
- [x] Interactive device registration on first run (TTY only; scripts keep
      silent defaults)
- [x] `product edit <bc>` / `product retire <bc>` (retired = hidden from
      listings, refused at sale, still resolvable by barcode; receipts keep
      their name snapshots) — through Backend + HTTP + CLI
- [x] `stock adjust <bc> <delta> [note]` — through Backend + HTTP + CLI
- [x] Purchase cost per intake (migration v3, `unit_cost_minor`, NULL =
      unknown) — core -> API -> CLI prompt -> phone COSTO field
- [x] Backups: `VACUUM INTO` snapshot at serve startup + every 6 h,
      `backups/` next to the DB, newest 7 kept
- [x] Default DB in per-user data dir (legacy ./scanersito.db honored with
      notice); `--version`; version 0.3.0 in core/manifest/APK
- [x] Phone: change server via double-tap on device name (old device rows
      remain server-side — cleanup is future work)

## Phase 2 — Client–Server (reprioritized ahead of the GUI, 2026-07)

### 2a — Server + online clients ✅ (2026-07)

- [x] UUID groundwork: migration v2 (uuid on products/devices/sales/movements
      + backfill), uuids stamped at insert; devices.token column
- [x] Vendored cpp-httplib v0.20.0 + nlohmann/json v3.11.3 (single headers, MIT)
- [x] Client-side `Cart` (pure logic) + atomic `SalesService::record_sale`
- [x] `core::Backend` seam; `LocalBackend`; CLI rewritten onto Backend+Cart
- [x] `net/`: `ApiServer` — HTTP+JSON API with device-token auth (401/404/409),
      requests serialized, per-device attribution
- [x] `net/`: `RemoteBackend` (same Backend contract over HTTP) + in-process
      protocol/remote tests (81 tests green)
- [x] CLI: `serve [--port]` (default 7350), `connect <url> --name --role`,
      `--local` override; clear "server unreachable" errors
- [x] E2E: two processes on localhost — remote registration, intake, sale;
      server DB authoritative; server-kill mid-session fails cleanly
- [ ] Hardware test: real LS2208 in remote-mode `sell` (user-run)
- [ ] LAN test from a second PC/phone on the shop router (user-run)

### 2b — Offline queue + sync (LATER, design groundwork done)

- [ ] Client stores movements/sales locally when server unreachable
- [ ] Sync protocol: upload ledgers by uuid (append-only merge), review queue
      for conflicts (duplicate barcode registrations, price races)
- [ ] Server-side merge rules + idempotent upload (uuid dedupe)

## Phase 2c — Android client (started 2026-07)

Pure C++ NativeActivity app (`platform/android/`), no Android Studio — CLI build via
gradlew (JDK 21, SDK, NDK 29.0.14206865, CMake, slangc from Vulkan SDK).
Package `io.nava.scanersito`, display name "scanersito". Uses the
vk_canvas engine (submodule at `framework/vk_canvas`) + scanersito
`core/` + `net/` (RemoteBackend) compiled for Android.

- [x] Add Vk_Canvas_Lb_LAW submodule at `framework/vk_canvas` (recursive)
- [x] `platform/android/` Gradle project (wrapper copied from the engine's proven
      android build; AGP 9.2.0, groovy DSL, abi splits arm64-v8a/x86_64)
- [x] CMake entry composing engine core + shaders + scanersito core/net +
      NativeActivity host; `net/` made portable (no ws2_32 on Android)
- [x] Milestone scene: header / empty sale / TOTAL bar via core::Money;
      `make_remote_backend()` proves the LAN client stack links on Android
- [x] `platform/android/build_android.bat` one-run build (+ `install` arg for adb)
- [x] APK renders on a real phone (safe-area insets via contentRect;
      NewCM Sans fonts, runtime MSDF atlas cached on device)
- [x] libusb as submodule (third_party/libusb, v1.0.30) for BOTH desktop
      (replaces FetchContent — fully offline builds) and Android
- [x] `UsbScanner::open_fd()` — LS2208 over USB OTG via
      libusb_wrap_sys_device; JNI UsbManager fd bridge (usb_host.cc),
      USB_DEVICE_ATTACHED intent + device filter (Zebra VID 0x05E0)
- [x] Connect screen: on-screen keypad for server IP, auto device name
      (movil-1..9), credentials persisted in internalDataPath/client.cfg
- [x] Sale screen: scan (raw-USB scanner poll + HID keyboard digits/Enter),
      Cart, tap row = remove one unit, EFECTIVO/YAPE/CANCELAR, atomic
      record_sale over HTTP, status strip, TOTAL bar
- [x] Scanner verified on device: permission flow, kernel-driver detach,
      HID-POS frames decoded (status `04 10 83`, data `11 10 03` + ASCII + CR)
- [ ] Phone e2e against a live server on the shop LAN: full sale recorded
      and visible in the server's `report today` (user-run)
- [x] Intake mode on the phone (VENTA/INGRESO toggle): scan unknown ->
      register on the fly (QWERTY form: name + price), known -> quantity
      prompt -> stock intake; activity log
- [ ] Purchase-cost tracking (owner request): migration v3 adding
      unit_cost_minor to stock_movements + form field + API field
- [ ] Reconnect/change-server UI (today: clear app data to re-run Connect)

## Phase 3 — `framework/` + `gui/` (Vulkan UI)

Notes banked: engine = vulkan_canvas_engine (Vk_Canvas_Lb_LAW), Windows path
confirmed working by owner, Vulkan SDK installed on dev PC, submodule will
live under `framework/`; engine has no input system (host owns event loop).

- [x] Add Vk_Canvas_Lb_LAW as git submodule (done in Phase 2c)
- [x] SPIKE PASSED (2026-07-16): one process drives TWO windows with TWO
      Renderers at 60fps each (`gui/spike/two_window_spike.cc`, self-
      verifying: prints SPIKE OK after 200 frames/window). Engine core has
      no global state — dual-display = two Renderer instances, one shared
      list model. `gui/` target now builds in the desktop build (needs
      Vulkan SDK for slangc).
### Shipped as v0.4.0 (2026-07-16)

- [x] `gui/src/sale_controller.*` — ALL GUI decisions as tested pure logic
      (11 unit tests); render layer displays, never decides
- [x] `gui/`: salesman window — cart rows with [-][+], EFECTIVO/YAPE/PLIN/
      TARJETA/CANCELAR, status strip, typed-barcode buffer
- [x] `gui/`: client window — same SaleController rendered read-only, big
      TOTAL, GRACIAS banner after payment (one list model, two renderings ✓)
- [x] Dual-monitor placement (client display on monitor 2 when present,
      side-by-side otherwise); salesman window owns all input
- [x] Scanner in the GUI loop: raw-USB UsbScanner poll + auto-retry, plus
      typed digits+Enter (wedge/manual)
- [x] GUI talks to `core::Backend` only — verified local AND remote
      (`--selftest` sold through a live HTTP server)
- [x] Fonts: NewCM Sans + MSDF atlas shared by BOTH renderers (single bake,
      two uploads); engine widgets used directly — no framework/ layer needed

## Spreadsheet catalog editing ✅ (2026-07)

- [x] `core/csv_catalog` — export/import (`;`-sep, comma decimals, UTF-8 BOM),
      quoted-field lexer; import flows through Backend (local OR remote),
      stock only via `ingreso` deltas, cost carried to the ledger; per-row
      error collection; round-trip is a no-op (8 tests)
- [x] `Product.barcode` — read-only join in the repo, added to protocol JSON
- [x] CLI: `export [file]`, `import [file]` (summary + skipped-row errors +
      double-import warning), `wedge` (scanner → keystrokes via SendInput)
- [ ] GUI buttons for export/import (today: CLI only) — maybe unnecessary
- [ ] Optional: import writes stock back / clears ingreso to prevent double-apply

## Catalog foundation — brands / categories / suppliers (v4) — v0.5.0

Scalable grouping layer ABOVE per-barcode SKUs, so a non-technical seller
enters consistent data and purchases are traceable. Names at the seam / ids in
the DB (find_or_create, case-insensitive); brand/category are transactionally-
maintained name caches on products (like `stock_cached`). UUID-enabled for a
future multi-store rollup (not built).

- [x] Migration v4: `brands`/`categories`/`suppliers` tables (uuid + NOCASE
      unique name); products `brand_id`/`category_id` + `category` cache;
      `stock_movements.supplier_id`; backfill legacy brand text; seed common
      Peru brands + categories
- [x] Domain + repos: Brand/Category/Supplier `find_or_create` + `list`;
      product read/create/update carry ids and keep name caches in sync
- [x] Services: `register_product`/`update_product` take brand+category NAMES;
      `intake` takes an optional supplier name — all resolved in-transaction
- [x] Backend seam + HTTP: brand/category on register/update, supplier on
      intake, `list_brands`/`list_categories`/`list_suppliers`
      (`GET /api/brands|categories|suppliers`); round-trip tested local + HTTP
- [x] CSV: 11-column header (`categoria` after `marca`, `proveedor` after
      `costo_unit`); `import --preview` dry-run (plan + per-row summary, writes
      nothing) — the bulk "confirm before writing" guard
- [x] CLI: `product add|edit` + `intake` prompt for brand/category/supplier;
      `suppliers` list command
- [ ] Phone: brand + categoria fields + tappable brand/category suggestion
      strip (from list_brands/categories) + supplier on intake — DEFERRED
      (form is a cramped single-focus QWERTY screen; needs a layout redesign
      and on-device verification. Wire format is additive/back-compatible, so
      the current phone still works against a v4 server)
- [ ] Sales-by-brand / by-category report + supplier supply-history view
      (data captured on movements now; surfacing is a later report)
- [ ] Method B — electronic receipt (SUNAT UBL 2.1 XML) intake: parse a
      supplier's Factura/Boleta, map lines to our barcodes via a learned
      mapping, preview → apply as intake (zero counting when XML is available)
- [ ] Purchases/delivery header table (supplier is on the intake movement for
      now; a header grouping a delivery is a later normalization)
- [ ] Multi-store rollup: per-store servers merged by UUID; a central view

### GUI INGRESO counting screen (Method A) — v0.5.0

Scan a package to count it; scan again = +1; or count a box by hand and TYPE
the number to override; unknown scan = register inline; CONFIRMAR = one
backend.intake per row with the session supplier.

- [x] `gui/src/intake_controller.*` — the counting logic as tested pure logic
      (12 unit tests): scan/+1, type-to-override count, inline register_and_add,
      set_active/remove, confirm (one intake/row + supplier), cancel, summary
- [x] `--selftest` intake leg: register inline -> type 11 -> confirm -> stock
      == 11 with supplier (venta + ingreso both proven, CI-able, windowless)
- [ ] Interactive rendering: `draw_intake` (count rows, active highlight, live
      count edit, inline registration panel + brand/category/supplier
      autocomplete + unit picker, confirm-summary), VENTA/INGRESO header
      toggle, input routing (USB=scan / digits=count; --keyboard heuristic
      >=6 chars = scan, 1-4 digits = count), `--intake` start flag — DEFERRED
      (unverifiable Vulkan UI without a display; logic + selftest land first)

### Later GUI polish

- [x] GUI intake COUNTING logic + selftest (render layer pending, above)
- [x] Borderless fullscreen (kiosk mode, in-app SALIR)
- [x] Customer display is opt-in (unsafe-hours toggle; --customer to start on)
- [x] --lean mode (no animations) for weak hardware
- [ ] Design doc retro-fit into docs/superpowers/specs/
- [ ] Wayland beep: terminal bell only — a real refusal sound needs an audio
      path (canberra/pipewire) or the scanner's own beeper config

## Raspberry Pi deployment (owner's plan: Pi as server, temporary)

- [x] Linux CMake portability (Threads/dl); build.sh with the Pi recipe
- [x] serve --backup-dir (USB stick — never the DB's own SD card)
- [ ] First real build+run on the Pi (user-run; script untested on hardware)
- [ ] systemd unit example for auto-start on boot
- [x] GUI on Linux (2026-07-21): engine grew its raw-Wayland backend
      (`platform/linux/` in the submodule: wayland-client + xkbcommon +
      xdg-shell, no toolkits) and `gui/` split into portable skeleton
      (`gui_main.cc`) + per-OS skins (`gui/src/os/{win32,wayland}_host.cc`
      behind `gui/src/host.hh`). Fullscreen kiosk toplevels (no decorations
      needed), selftest green on Linux. Windows host moved verbatim but
      needs one rebuild on the Windows PC to confirm.

## Phase 4 — Ecosystem

- [ ] PostgreSQL backend for the db driver interface
- [ ] Device roles enforced server-side (sale point / register / admin)
- [ ] Server backups (`VACUUM INTO` on schedule) — owner flagged as important
- [ ] `mcp/` interface
- [ ] Android client (native, speaks the same HTTP API)

