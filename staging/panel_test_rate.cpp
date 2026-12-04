/*
 * Measures the scan rate of panel_test's scan loop (no clock waits, same write order).
 * The panels stay black, so nothing lights up.
 *
 * Build from staging/:
 *   g++ -std=c++17 -O2 -Wall -Wextra panel_test_rate.cpp -lpigpio -lpthread -lrt -o panel_test_rate
 * Run:
 *   sudo ./panel_test_rate [seconds]
 */

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>

extern "C" {
#include <pigpio.h>
}

namespace {

struct GroupPins {
    int r1, g1, b1, r2, g2, b2;
};

constexpr int kGroupCount = 2;
constexpr GroupPins kGroupPins[kGroupCount] = {
    {11, 27, 7, 8, 9, 10},
    {12, 5, 6, 19, 13, 20},
};
constexpr int kAddrLines = 5;
constexpr int kAddrPins[kAddrLines] = {22, 23, 24, 25, 15};
constexpr int kClkPin = 17;
constexpr int kLatPin = 4;
constexpr int kOePin = 18;
constexpr int kChainCols = 256;
constexpr int kScanRows = 1 << kAddrLines;
constexpr int kColorBits = 4;
constexpr int kLowestBit = 8 - kColorBits;
constexpr unsigned kBaseDelayUs = 4;

uint32_t dataPinMask() {
    uint32_t mask = 0;
    for (const GroupPins& p : kGroupPins) {
        for (int pin : {p.r1, p.g1, p.b1, p.r2, p.g2, p.b2}) {
            mask |= 1u << pin;
        }
    }
    return mask;
}

// Black frame, so every data pin stays low. The write sequence matches panel_test.cpp.
void shiftClock() {
    const uint32_t clkBit = 1u << kClkPin;
    gpioWrite_Bits_0_31_Clear(dataPinMask());
    gpioWrite_Bits_0_31_Set(clkBit);
    gpioWrite_Bits_0_31_Clear(clkBit);
}

void scanFrame() {
    for (int bit = 7; bit >= kLowestBit; --bit) {
        for (int addr = 0; addr < kScanRows; ++addr) {
            for (int clock = 0; clock < kChainCols; ++clock) {
                shiftClock();
            }
            gpioWrite(kOePin, 1);
            for (int i = 0; i < kAddrLines; ++i) {
                gpioWrite(kAddrPins[i], (addr >> i) & 1);
            }
            gpioWrite(kLatPin, 1);
            gpioWrite(kLatPin, 0);
            gpioWrite(kOePin, 0);
            gpioDelay((1u << (bit - kLowestBit)) * kBaseDelayUs);
        }
    }
}

}  // namespace

int main(int argc, char** argv) {
    const double seconds = argc > 1 ? std::atof(argv[1]) : 5.0;

    if (gpioInitialise() < 0) {
        std::fprintf(stderr, "pigpio init failed (run with sudo on the Pi)\n");
        return 1;
    }
    for (const GroupPins& p : kGroupPins) {
        for (int pin : {p.r1, p.g1, p.b1, p.r2, p.g2, p.b2}) {
            gpioSetMode(pin, PI_OUTPUT);
        }
    }
    for (int pin : kAddrPins) {
        gpioSetMode(pin, PI_OUTPUT);
    }
    gpioSetMode(kClkPin, PI_OUTPUT);
    gpioSetMode(kLatPin, PI_OUTPUT);
    gpioSetMode(kOePin, PI_OUTPUT);

    using Clock = std::chrono::steady_clock;
    const auto begin = Clock::now();
    const auto end = begin + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(seconds));

    long scans = 0;
    long long longest_us = 0;
    while (Clock::now() < end) {
        const auto scan_start = Clock::now();
        scanFrame();
        const auto scan_us = std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - scan_start).count();
        ++scans;
        if (scan_us > longest_us) longest_us = scan_us;
    }

    const double elapsed = std::chrono::duration<double>(Clock::now() - begin).count();
    std::printf("%.1f scans/s, longest scan %lld us\n", scans / elapsed, longest_us);

    gpioWrite(kOePin, 1);
    gpioTerminate();
    return 0;
}
