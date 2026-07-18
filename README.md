# scanersito

Barcode-scanner-driven inventory & point-of-sale for a micro-market.
Scan a product → it appears with name, size and price, the running total at
the bottom → confirm the sale → stock decreases. See `CLAUDE.md` for the full
project vision and architecture rules.

## Layout

One platform-agnostic core; every platform is an equal peer under
`platform/<name>/`, building into `build/<name>/`.

| Folder | What it is |
|---|---|
| `core/` | Business logic + database layer (SQLite now, PostgreSQL-ready). Zero UI deps. Includes the `Backend` seam every client uses. |
| `net/` | The LAN API: HTTP+JSON server (`ApiServer`) and client (`RemoteBackend`), device-token auth. |
| `scanner/` | Zebra LS2208 raw-USB access (libusb, cross-platform). |
| `cli/` | The `scanersito` terminal client (desktop). OS-specific bits live in `cli/src/os/`. |
| `platform/` | Per-platform build entries & hosts: `windows/`, `linux/`, `android/` (the phone client — pure C++ NativeActivity on the vk_canvas engine). |
| `framework/` | `vk_canvas` — the Vulkan canvas/UI engine (git submodule). |
| `tests/` | Unit + protocol tests (stdlib harness, in-memory SQLite, in-process HTTP). |
| `third_party/` | Vendored single-file deps: sqlite3, cpp-httplib, nlohmann/json. |

## Build

Desktop needs CMake ≥ 3.24 + a C++17 toolchain (first configure fetches
libusb). Android needs JDK 21, Android SDK, NDK 29, and slangc (Vulkan SDK).

```
platform\windows\build.bat                     # -> build\windows\
platform/linux/build.sh                        # -> build/linux/
platform\android\build_android.bat [install]   # -> build\android\ (APK)

build\windows\tests\scanersito_tests.exe       # run the test suite
```

## Use

```
scanersito [--db <path>] [--keyboard] [--pid <hex>] <command>

sell                     interactive sale: scan items, running total,
                         'done cash|yape|plin|card', 'cancel', 'qty', 'remove'
intake                   goods received: scan, quantity + optional unit cost
product [add|list|find <text>|edit <bc>|retire <bc>]
price set <barcode> <price>
stock [--negative]       stock report / negative-stock audit
stock adjust <bc> <n>    manual correction (recount, breakage); n may be negative
report [today|YYYY-MM-DD]  sales for a LOCAL calendar day, totals by payment
listen                   raw scanner monitor (hex dump + decoded barcode)
parse <code>             offline EAN/UPC parse (symbology, country, check digit)
--version                print the version
```

Without `--db`, the database lives in the per-user data dir
(`%LOCALAPPDATA%\scanersito\` on Windows). `serve` snapshots it into a
`backups/` folder next to it at startup and every 6 hours (newest 7 kept).

`--keyboard` runs any flow without the hardware: type barcodes and press
Enter. Unknown barcodes offer inline product registration; selling below
recorded stock warns but never blocks (fix later with `stock --negative` +
an adjustment).

## Desktop GUI (dual display)

`build\windows\gui\scanersito_gui.exe` — the sale-point GUI. Starts
**seller-only**; the customer display (read-only mirror on the second
monitor) is opt-in via the `cliente: si/no` header button — at unsafe hours
a glowing second screen is an invitation, so it stays off unless you turn it
on (`--customer` starts with it on). Same flags as the CLI (`--db`,
`--local`, `--keyboard`, `--pid`) plus `--lean` (no animations, longer
sleeps — for weak hardware) and `--selftest` (headless wiring proof). Scan
with the USB scanner or type the barcode + Enter; SALIR button or ESC exits.

## Bulk editing with a spreadsheet (LibreOffice / Excel)

Editing lots of products on the phone is slow. Instead, use a spreadsheet:

```
scanersito export catalogo.csv     # write the catalog out
#  → open catalogo.csv in LibreOffice/Excel; change prices, add rows,
#    and fill the "ingreso" column with what a delivery brought (+ optional
#    "costo_unit"). The "stock" column is read-only — stock only changes
#    through "ingreso".
scanersito import catalogo.csv     # apply it (prints a summary; bad rows skipped)
```

CSV is `;`-separated with comma decimals (Spanish-locale spreadsheet default)
and a UTF-8 BOM so Excel reads accents. Import flows through the same backend
operations as every client, so it works against the local DB **or** the LAN
server, and every stock change stays a ledger movement. Note: `ingreso` is a
per-delivery delta — don't import the same file twice, and export a fresh one
for the next delivery.

**Scanner into a spreadsheet:** the LS2208 is in OPOS mode (silent until our
app drives it), so it can't type into Excel directly. Run `scanersito wedge`
— it opens the scanner and types each scan + Enter into the focused window.
Keeps one scanner mode for everything.

## Raspberry Pi as the server

The CLI + server build on Linux (`platform/linux/build.sh` — see its header
for the Pi recipe). A Pi Zero 2 W already handles a micro-market: run
`scanersito serve --db /home/pi/shop.db --backup-dir /media/usb/backups`
(backups must live on DIFFERENT media than the SD card holding the DB).
Clients (Windows GUI, phone, CLI) `connect` to it as usual. The GUI itself
stays on Windows until the engine's Wayland backend exists.

## Client–server (LAN)

One PC runs the server (owns the database); every device is a client:

```
scanersito serve [--port 7350]        # on the shop PC
scanersito connect http://192.168.1.10:7350 --name caja-2 --role sale_point
```

After `connect`, every command on that device runs against the server
(each device gets a secret token; sales/movements are attributed to it).
`--local` forces the local database again. Designed for an offline LAN
(router without internet); the sale cart lives on the client and is
submitted in one atomic request, so a crashed client never leaves a
half-written sale.

## Hardware

The Zebra LS2208 is configured in "IBM Hand-held USB with Full Disable"
(OPOS) mode and rebound to the libusbK driver with Zadig — it is not a HID
keyboard. Default PID 0x1300, overridable with `--pid`.
