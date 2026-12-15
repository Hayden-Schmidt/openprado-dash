// Replays a capture log through the elm327 core and prints the resulting state.
//   replay <capture.log> [--expect-running]
// Lines: "T <ms> <text>" (command the original run sent), "R <ms> <text>" (adapter line, or
// ">" for the prompt), '#' comments. R lines are fed back; T lines trigger elm327_next_tx at
// that time so the core's state machine advances exactly as it did on the car.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../main/obd/elm327.h"

int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "usage: replay <capture.log> [--expect-running]\n"); return 2; }
    int expect_running = argc > 2 && strcmp(argv[2], "--expect-running") == 0;
    FILE *f = fopen(argv[1], "r");
    if (!f) { perror(argv[1]); return 2; }
    elm327_t e;
    elm327_init(&e);
    elm327_reset(&e, 0);
    char ln[256];
    unsigned long mismatches = 0, lineno = 0;
    uint32_t last = 0;
    while (fgets(ln, sizeof ln, f)) {
        lineno++;
        char dir = ln[0];
        if (dir != 'T' && dir != 'R') continue;
        char *p = ln + 1;
        char *end;
        unsigned long t = strtoul(p, &end, 10);
        if (end == p) continue;
        while (*end == ' ') end++;
        size_t n = strlen(end);
        while (n && (end[n - 1] == '\n' || end[n - 1] == '\r')) end[--n] = 0;
        last = (uint32_t)t;
        if (dir == 'T') {
            uint8_t buf[32];
            size_t m = elm327_next_tx(&e, buf, sizeof buf, last);
            if (m == 0 || m - 1 != n || memcmp(buf, end, n) != 0) {
                mismatches++;
                printf("line %lu: log sent '%s' but core sent '%.*s'\n", lineno, end, m ? (int)(m - 1) : 0, (char *)buf);
            }
        } else if (strcmp(end, ">") == 0) {
            elm327_feed(&e, (const uint8_t *)">", 1, last);
        } else {
            elm327_feed(&e, (const uint8_t *)end, n, last);
            elm327_feed(&e, (const uint8_t *)"\r", 1, last);
        }
    }
    fclose(f);
    vehicle_state_t s;
    elm327_fill_state(&e, &s, last);
    const elm327_errors_t *er = elm327_errors(&e);
    printf("t=%u link=%u stale=%d proto=%c pids=%u seq=%u\n", (unsigned)last, s.link, s.stale,
           s.protocol ? s.protocol : '-', s.pid_count, (unsigned)s.sequence);
    printf("rpm=%d speed=%d coolant=%d intake=%d load=%d thr=%d map=%d batt_mv=%d (65535/-32768 = unknown)\n",
           s.rpm, s.speed_kph, s.coolant_c, s.intake_c, s.load_pct, s.throttle_pct, s.map_kpa, s.batt_mv);
    printf("errors: timeouts=%u no_data=%u unable=%u bus=%u q=%u parse=%u ovf=%u garbage=%u restarts=%u reinits=%u dead=%u\n",
           (unsigned)er->timeouts, (unsigned)er->no_data, (unsigned)er->unable, (unsigned)er->bus_err,
           (unsigned)er->unknown_cmd, (unsigned)er->parse_err, (unsigned)er->overflow, (unsigned)er->garbage,
           (unsigned)er->init_restarts, (unsigned)er->reinits, (unsigned)er->pid_dead);
    if (mismatches) printf("%lu command mismatches\n", mismatches);
    if (expect_running && (s.link != VEH_LINK_RUNNING || mismatches)) return 1;
    return 0;
}
