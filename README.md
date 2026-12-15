# PradoDash

ESP32-C3 + LVGL dashboard for a 2005 Toyota Land Cruiser Prado 120 (CSC164, 1GR-FE 4.0 V6 petrol),
fed by a Bluetooth LE ELM327 OBD2 adapter. Speed as a big number, RPM as a ring round the rim,
swipe for coolant / engine / battery+trip / diagnostics, long-press for settings.

| Env (firmware) | Board | Notes |
|---|---|---|
| `round` | 1.28" round GC9A01 240x240, touch | primary dash |
| `rect` | Waveshare ESP32-C3-LCD-1.47 172x320, no touch | same firmware, one glanceable page |
| `round_sim` / `rect_sim` | either | pretends to BE an ELM327 (desk-test rig for the other board) |

Layout: `firmware/main` (drivers, BLE central, OBD task, pipeline), `firmware/main/obd` (sans-IO ELM327
core, pure C), `firmware/gui` (LVGL pages), `sim` (SDL2 simulator), `firmware/test_host` (host tests),
`docs` (flow design, in-car checklist, screenshots).

## Commands
```powershell
.\scripts\build-tests.ps1                 # host tests (pure C)
pio run -d sim -e sim_round               # simulator, then run sim\.pio\build\sim_round\program.exe
pio run -d firmware -e round -t upload    # flash the round board (plug it in first)
pio device monitor -d firmware -e round   # serial log (raw ELM traffic = lines containing "CAP ")
.\scripts\check.ps1                       # everything, before committing
```
Simulator: `program.exe [--scenario drive|overtemp|lost|unknown|idle] [--page N] [--shot <ms> out.png]`;
mouse-drag to swipe pages, hold to open settings.

See `docs/IN_CAR_CHECKLIST.md` before the first drive and `docs/DEVELOPMENT_SETUP.md` for the Windows setup.
