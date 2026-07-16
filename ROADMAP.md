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

## Phase 2 — `framework/` + `gui/` (Vulkan UI) ⬅ NEXT

- [ ] Add Vk_Canvas_Lb_LAW as git submodule; extract build config + init code
      only (Hybrid Strategy — no demo UI copy-paste)
- [ ] Design doc: window/renderer architecture, widget model, event loop
- [ ] `framework/`: minimal widget set needed by the POS (text, list, panel)
- [ ] `gui/`: salesman window — sale list + actions (done/cancel/qty/remove)
- [ ] `gui/`: client-facing window — same list model, read-only + TOTAL
- [ ] Dual-monitor placement; one list model rendered two ways (hard rule)
- [ ] Scanner events into the GUI event loop (reuse `scanner/` + input queue)

## Phase 3 — Multi-client / server

- [ ] Split: server owns DB + services; clients speak a protocol (TBD)
- [ ] PostgreSQL backend for the db driver interface
- [ ] Device roles enforced (sale point / register / admin)
- [ ] `mcp/` interface
- [ ] Android (or other) client
