/*
 * Measures how many full panel scans run per second. The panels stay black, so nothing lights up.
 *
 * Build from staging/:
 *   g++ -std=c++17 -O2 -Wall -Wextra -Ithird_party/crow panel_driver.cpp panel_driver_hw.cpp scan_rate.cpp -lpigpio -lpthread -lrt -o scan_rate
 * Run:
 *   sudo ./scan_rate [seconds]
 */

#include "panel_driver.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>

int main(int argc, char** argv) {
    const double seconds = argc > 1 ? std::atof(argv[1]) : 5.0;

    std::string error;
    if (!panel_driver::load("panels.json", &error) || !panel_driver::start(&error)) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 1;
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
