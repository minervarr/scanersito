# scanersito

Barcode-scanner-driven inventory & point-of-sale for a micro-market.
Scan a product → it appears with name, size and price, the running total at
the bottom → confirm the sale → stock decreases. See `CLAUDE.md` for the full
project vision and architecture rules.

## Layout

| Folder | What it is |
|---|---|
| `core/` | Business logic + database layer (SQLite now, PostgreSQL-ready). Zero UI deps. Includes the `Backend` seam every client uses. |
| `net/` | The LAN API: HTTP+JSON server (`ApiServer`) and client (`RemoteBackend`), device-token auth. |
| `scanner/` | Zebra LS2208 raw-USB access (libusb over the libusbK driver). |
| `cli/` | The `scanersito` terminal interface. |
| `tests/` | Unit + protocol tests (stdlib harness, in-memory SQLite, in-process HTTP). |
| `third_party/` | Vendored single-file deps: sqlite3, cpp-httplib, nlohmann/json. |

## Build

Requires MSVC Build Tools + Ninja + CMake ≥ 3.24 (first configure needs
internet for libusb).

```
build.bat            # or: pwsh build_msvc.ps1
build\tests\scanersito_tests.exe   # run the test suite
```

## Use

```
scanersito [--db <path>] [--keyboard] [--pid <hex>] <command>

sell                     interactive sale: scan items, running total,
                         'done cash|yape|plin|card', 'cancel', 'qty', 'remove'
intake                   goods received: scan, enter quantity, stock goes up
product [add|list|find <text>]
price set <barcode> <price>
stock [--negative]       stock report / negative-stock audit
report today             completed sales + totals by payment method
listen                   raw scanner monitor (hex dump + decoded barcode)
parse <code>             offline EAN/UPC parse (symbology, country, check digit)
```

`--keyboard` runs any flow without the hardware: type barcodes and press
Enter. Unknown barcodes offer inline product registration; selling below
recorded stock warns but never blocks (fix later with `stock --negative` +
an adjustment).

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
