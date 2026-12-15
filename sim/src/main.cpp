// PradoDash LVGL simulator. Resolution comes from the board profile (-DBOARD_PROFILE_*).
// Usage: program.exe [--scenario drive|overtemp|lost|unknown|idle] [--page N] [--shot <ms> <file.png>]
#include <SDL2/SDL.h>

#include <cstdio>
#include <cstring>
#include <cstdlib>

#include "board_profile.h"
#include "fixture.hpp"
#include "gui_app.hpp"
#include "lvgl.h"
#include "shot.hpp"
#include "vehicle_state.h"

int main(int argc, char *argv[]) {
    uint32_t shot_at_ms = 0;
    const char *shot_path = nullptr;
    Scenario scenario = Scenario::Drive;
    int page = -1;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--shot") == 0 && i + 2 < argc) {
            shot_at_ms = static_cast<uint32_t>(std::atol(argv[i + 1]));
            shot_path = argv[i + 2];
            i += 2;
        } else if (std::strcmp(argv[i], "--scenario") == 0 && i + 1 < argc &&
                   parse_scenario(argv[i + 1], &scenario)) {
            i += 1;
        } else if (std::strcmp(argv[i], "--page") == 0 && i + 1 < argc) {
            page = std::atoi(argv[++i]);
        } else {
            std::fprintf(stderr,
                         "usage: %s [--scenario drive|overtemp|lost|unknown|idle] [--page N] "
                         "[--shot <ms> <file.png>]\n",
                         argv[0]);
            return 1;
        }
    }

    // Without this a scaled Windows display can put the window partly off-screen.
    SDL_SetHint(SDL_HINT_WINDOWS_DPI_AWARENESS, "system");
    lv_init();

    lv_display_t *disp = lv_sdl_window_create(BOARD_DISP_WIDTH, BOARD_DISP_HEIGHT);
    if (disp == nullptr) {
        std::fprintf(stderr, "sim: failed to create SDL/LVGL display\n");
        return 1;
    }
    lv_sdl_window_set_title(disp, "PradoDash sim");
    lv_sdl_window_set_resizeable(disp, false);
    lv_sdl_mouse_create();

    SDL_Window *window = lv_sdl_window_get_window(disp);
    if (window != nullptr) {
        SDL_Rect b;
        if (SDL_GetDisplayUsableBounds(0, &b) == 0) {
            int w = 0, h = 0;
            SDL_GetWindowSize(window, &w, &h);
            SDL_SetWindowPosition(window, b.x + (b.w - w) / 2, b.y + (b.h - h) / 2);
        }
    }

    gui_app_init();
    if (page >= 0) gui_app_goto_page(page);
    std::printf("sim: window open at %dx%d\n", BOARD_DISP_WIDTH, BOARD_DISP_HEIGHT);

    // Do not poll SDL events here: LVGL's SDL timer already does (a second loop starves it).
    const uint32_t start_ms = SDL_GetTicks();
    for (;;) {
        const uint32_t elapsed = SDL_GetTicks() - start_ms;
        const vehicle_state_t frame = make_fixture(scenario, elapsed);
        gui_app_update(frame, elapsed);

        const uint32_t idle_ms = lv_timer_handler();

        if (shot_path != nullptr && elapsed >= shot_at_ms) {
            lv_refr_now(nullptr);
            return shot_write_active_screen(shot_path) ? 0 : 1;
        }
        SDL_Delay(idle_ms < 5 ? 5 : idle_ms);
    }
}
