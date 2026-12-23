# RECOG4: checking recognition on the PS5 12.60

Nothing needs to be deleted before the test: the old `state.json` is picked up, the names are updated by the very first scan (≤ 1 min).

## What to check
| # | Service running | Expected |
|---|---|---|
| 1 | Kraken Mount | Tile "Kraken Mount" → `:8097` (previously "Unknown service :8097") |
| 2 | Transmission | A single Transmission tile → `:9091`. There is no separate unknown `:9092` any more; port 9092 is given in `tile.links` (the UI button is made by ux4) |
| 3 | Transmission: stop only the daemon, keep the manager | The tile stays and leads to `:9092` (the settings page) |
| 4 | LiveShell | LiveShell tile → `:9050`. **Run a full scan: LiveShell must keep working.** Previously a full scan stopped it: 9049 is its stop port, a single connection is enough |
| 5 | ShadowMount+ instead of Kraken Mount | Tile "ShadowMountPlus" → `:10101` |
| 6 | Web File Manager, HSM, Leonida, Payload Manager | Tiles are in place, as before |
| 7 | Showing unknowns is on | `:9295` is called "Remote Play (system)"; the others get a name from the title/banner; "Possibly X (:port)" — only the port matched |
| 8 | Any other payloads with a web page | A tile with a name; if not — send the data below |

While Kraken Mount is running, the ShadowMount+ port will **not be** in the list: Kraken Mount answers on ShadowMount+'s API at `:8097` and at
`127.0.0.1:10101`; the second address is reachable only by the console itself, and by the 2026-12-20 decision ps5-dash does not scan loopback.

If 9049 was pinned (`man:u4` in the 189170e log), the tile stays without a status check; it can be deleted.

## What to send
1. `http://<ip>:10000/api/v1/state` (save as JSON) after a full scan, with the services running.
2. `/data/ps5-dash/log/ps5-dash.log`.
3. For an unidentified one: the payload's name and what opens on its port. The `discovery.title` field is already in state.
