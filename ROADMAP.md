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

## Phase 1.5 — Hardening (do alongside Phase 2 as needed)

- [ ] Remove `git_wrapper.exe` from the repo history/index + .gitignore it (owner's call)
- [ ] `report <date>` / date ranges; local-time day boundaries (currently UTC)
- [ ] Interactive device registration (name + role) instead of auto `caja-1`
- [ ] Product deactivation command (`product retire`), edit name/size
- [ ] Backup story for `scanersito.db` (copy/`VACUUM INTO` on exit?)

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

## Phase 3 — `framework/` + `gui/` (Vulkan UI)

Notes banked: engine = vulkan_canvas_engine (Vk_Canvas_Lb_LAW), Windows path
confirmed working by owner, Vulkan SDK installed on dev PC, submodule will
live under `framework/`; engine has no input system (host owns event loop).

- [ ] Add Vk_Canvas_Lb_LAW as git submodule; extract build config + init code
      only (Hybrid Strategy — no demo UI copy-paste)
- [ ] Design doc: window/renderer architecture, widget model, event loop
- [ ] `framework/`: minimal widget set needed by the POS (text, list, panel)
- [ ] `gui/`: salesman window — sale list + actions (done/cancel/qty/remove)
- [ ] `gui/`: client-facing window — same list model, read-only + TOTAL
- [ ] Dual-monitor placement; one list model rendered two ways (hard rule)
- [ ] Scanner events into the GUI event loop (reuse `scanner/` + input queue)
- [ ] GUI talks to `core::Backend` only (works local AND remote for free)

## Phase 4 — Ecosystem

- [ ] PostgreSQL backend for the db driver interface
- [ ] Device roles enforced server-side (sale point / register / admin)
- [ ] Server backups (`VACUUM INTO` on schedule) — owner flagged as important
- [ ] `mcp/` interface
- [ ] Android client (native, speaks the same HTTP API)
