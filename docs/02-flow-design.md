# Stage 2: flow design (approval gate)

## Screen navigation (round, touch)
```mermaid
stateDiagram-v2
    [*] --> Splash
    Splash --> Connecting: min 2 s
    Connecting --> Home: link RUNNING
    Connecting --> Connecting: retry (backoff)
    state Pages {
        Home --> Coolant: swipe left
        Coolant --> Engine: swipe left
        Engine --> Voltage: swipe left
        Voltage --> Diag: swipe left
        Diag --> Home: swipe left
        Home --> Diag: swipe right
    }
    Pages --> Status: swipe down
    Status --> Pages: swipe up / timeout
    Pages --> Settings: long-press 2 s
    Settings --> Pages: back
    Pages --> LinkLost: link STALE/LOST (overlay)
    LinkLost --> Pages: data resumes
    Pages --> OverTemp: coolant >= warn (overlay, outranks nav)
    OverTemp --> Pages: coolant < warn - hysteresis
```
Rules: warning overlays always outrank page navigation (OpenApex "rider page never overrides maneuver"); Diagnostics is never shown over an active warning; rect board has no touch, shows Home-equivalent tile/list only.

## Data pipeline
```mermaid
flowchart LR
    ELM[ELM327 BLE] -->|notify bytes| RX[rx queue]
    RX --> OBD[obd_task: elm327 sans-IO + scheduler]
    OBD -->|mutex| VS[(vehicle_state)]
    VS -->|snapshot| PIPE[pipeline: EMA, units, thresholds, interp]
    PIPE --> GUI[gui_app_update]
    GUI -. callbacks: units, clear DTC .-> OBD
    OBD --> LOG[(raw TX/RX ring: serial/flash)]
```

## Connection FSM
`IDLE → SCAN → CONNECT → DISCOVER → INIT(ATZ..) → PROTO_DETECT(0100/ATDPN) → PID_SCAN(0100/0120/0140) → RUNNING → STALE(>2 s no data) → RECONNECT(exp backoff 1,2,4,8 s, cap 15) → INIT`

## Poll schedule
Fast lane every cycle: 010C RPM, 010D speed (one multi-PID request on CAN). Slow lane round-robin, one per cycle: 0105 coolant, 0104 load, 0111 throttle, 010F intake, 010B MAP, ATRV. Only PIDs present in the car's own bitmap are polled.

## Thresholds (defaults, editable in Settings)
Redline 5500 rpm (amber from 5000); coolant warn 105 C, hysteresis 5 C; stale 2000 ms; battery low 11.8 V.

## Page content (round 240)
Home: speed number centre, RPM arc rim, coolant chip. Coolant: arc 40-120 C + number. Engine: load/throttle/intake/MAP bars. Voltage/Trip: volts, trip km (integrated speed). Diagnostics: protocol, supported PIDs, error counts, link state.

## As built (deviations from the diagrams above)
- Swipe-down Status is merged into the **Diagnostics** page (link, protocol, PIDs, errors); no separate status page.
- Long-press (1.2 s) opens **Settings** (redline, coolant warning, brightness; persisted to NVS, debounced 1 s); BACK returns to the page you were on.
- Over-temp is a full-panel blinking overlay on LVGL's top layer, so it outranks navigation and Settings. The link banner (SEARCHING ADAPTER / CONNECTING / READING ECU / NO DATA / RECONNECTING) is on the same layer; stale data dims the active page to 40 %.
- Rect panel (no touch): single glanceable page, no navigation.
- Speed/volts use a procedural seven-segment widget (LVGL's biggest bundled font is 48 px); the RPM ring is 35 integer-trig ticks (200 rpm each), zones follow the redline setting.
- Poll schedule as built: each cycle 010C, 010D, then one slow PID (0105, 0104, 0111, 010F, 010B); ATRV replaces the slow slot every 8th cycle. Single-PID requests (no multi-PID batching yet).
