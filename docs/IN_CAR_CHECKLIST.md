# In-car checklist (first drive)

## Before leaving the desk
1. **Find out if the ELM327 is BLE.** On a phone, open nRF Connect (or LightBlue) and scan. If the adapter
   (often named OBDII / V-LINK / ELM327 / IOS-Vlink) appears in the BLE scan it works with this dash. If it
   only appears in the phone's Bluetooth *settings* (classic pairing), it is Classic Bluetooth and the C3
   boards cannot talk to it: use a BLE ELM327 (~$15, e.g. Vgate iCar Pro BLE / vLinker BLE).
2. Flash: `pio run -d firmware -e round -t upload`, then `pio device monitor -d firmware -e round`.
   Expected log: `PradoDash started`, `host synced`, `adv ...` lines for every BLE device nearby (your
   adapter should show a `score>0`), `READY (mtu=... notify=0x... write=0x...)`, then `CAP T/R` lines.
3. Optional bench test with no adapter: flash the *other* board with `-e rect_sim` (or `round_sim`).
   It advertises as `OBDII-SIM` and replays a scripted Prado drive; the dash should connect and animate.

## In the car
- Power the dash from an **ignition-switched** 5 V USB feed (cig lighter), not always-on, and not the OBD
  port itself (pin 16 is always-live battery). Cranking dips can brown out the board; if it resets while
  starting, start the engine first, then plug in.
- Plug the ELM327 into the OBD port (under the dash, driver side). Ignition ON (engine running is best).
- The dash scans (banner SEARCHING ADAPTER) -> connects -> READING ECU -> live data. First connect saves the
  adapter address so later boots connect immediately.

## What to look for / report back
- Diagnostics page (swipe left x4): protocol (expect CAN 11/500 = "6"), PID count, error count.
- Idle RPM ~700-800, speed vs speedometer, coolant warms to ~85-92 C.
- Raw capture: from the serial log keep lines containing `CAP ` (format `CAP T|R <ms> <text>`). That file
  replays through `firmware/test_host/replay.c` so any parser problem on the real car becomes a test.
- If it never finds the adapter: check serial `adv` lines for its name and set `-DPRADO_ELM_NAME_HINT=\"name\"`
  in `firmware/platformio.ini` build_flags.
