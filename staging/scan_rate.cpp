/*
 * Measures how many full panel scans run per second. The panels stay black, so nothing lights up.
 *
 * Build from staging/:
 *   g++ -std=c++17 -O2 -Wall -Wextra -Ithird_party/crow panel_driver.cpp panel_driver_hw.cpp scan_rate.cpp -lpigpio -lpthread -lrt -o scan_rate
 * Run:
 *   sudo ./scan_rate [seconds] [gray 0-255 | checker]
 * With a gray level, the letterboxed area is filled at that level. "checker" alternates white and black on every LED.
 * Without a second argument the panels stay black.
 */

#include "panel_driver.h"

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#ifdef __linux__
#include <pthread.h>
#include <sched.h>
#endif

namespace {

// Height of each black bar as a fraction of the display: 11 of the 157 rows in ffmpeg_show's default letterbox.
constexpr double kLetterboxBar = 11.0 / 157.0;

}  // namespace

int main(int argc, char** argv) {
    const double seconds = argc > 1 ? std::atof(argv[1]) : 5.0;

#ifdef __linux__
    // Set PANEL_REALTIME=1 for real-time priority, so ordinary processes can't preempt the scan.
    // It can starve kernel work on the same core, so leave it off unless testing that.
    if (std::getenv("PANEL_REALTIME")) {
        sched_param param{};
        param.sched_priority = 80;
        if (pthread_setschedparam(pthread_self(), SCHED_FIFO, &param) != 0) {
            std::fprintf(stderr, "could not set real-time priority (run with sudo)\n");
        }
    }
#endif

    std::string error;
    if (!panel_driver::load("panels.json", &error) || !panel_driver::start(&error)) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 1;
    }

    if (argc > 2) {
        // "checker" alternates white and black on every LED, with no bars. Otherwise a gray level fills the letterboxed area.
        const bool checker = std::strcmp(argv[2], "checker") == 0;
        const auto level = static_cast<std::uint8_t>(std::atoi(argv[2]));
        for (const panel_driver::Panel& p : panel_driver::panels()) {
            for (int row = 0; row < p.pixel_h; ++row) {
                for (int col = 0; col < p.pixel_w; ++col) {
                    const double x = p.x_cm + (col + 0.5) * p.w_cm / p.pixel_w;
                    const double y = p.y_cm + (p.pixel_h - row - 0.5) * p.h_cm / p.pixel_h;
                    const double v = y / panel_driver::height_cm();
                    if (checker) {
                        const std::uint8_t on = (row + col) % 2 == 0 ? 255 : 0;
                        panel_driver::draw(x / panel_driver::width_cm(), v, on, on, on);
                        continue;
                    }
                    // Leave black bars top and bottom, as ffmpeg_show's letterbox does for 4:3 video.
                    if (v < kLetterboxBar || v > 1.0 - kLetterboxBar) continue;
                    panel_driver::draw(x / panel_driver::width_cm(), v, level, level, level);
                }
            }
        }
    }

    using Clock = std::chrono::steady_clock;
    const auto begin = Clock::now();
    const auto end = begin + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(seconds));

    long scans = 0;
    long long longest_us = 0;
    while (Clock::now() < end) {
        const auto scan_start = Clock::now();
        panel_driver::present();
        const auto scan_us = std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - scan_start).count();
        ++scans;
        if (scan_us > longest_us) longest_us = scan_us;
    }

    const double elapsed = std::chrono::duration<double>(Clock::now() - begin).count();
    std::printf("%.1f scans/s, longest scan %lld us\n", scans / elapsed, longest_us);

    panel_driver::stop();
    return 0;
}
