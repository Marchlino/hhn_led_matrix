#include "panel_driver.h"

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

extern "C" {
#include <pigpio.h>
}

namespace panel_driver {

namespace {

// BCM pins, same wiring as panel_test.cpp. Plug 1 is group 0, plug 2 is group 1.
struct GroupPins {
    int r1, g1, b1, r2, g2, b2;
};

constexpr int kGroupCount = 2;
constexpr GroupPins kGroupPins[kGroupCount] = {
    {11, 27, 7, 8, 9, 10},
    {12, 5, 6, 19, 13, 20},
};
constexpr int kAddrLines = 5;
constexpr int kAddrPins[kAddrLines] = {22, 23, 24, 25, 15};  // A, B, C, D, E
constexpr int kClkPin = 17;
constexpr int kLatPin = 4;
constexpr int kOePin = 18;

constexpr int kPanelCols = 64;
// Columns in each plug's serial chain. Plug 1 has 4 panels, plug 2 has 2.
constexpr int kGroupCols[kGroupCount] = {256, 128};
// Rows per half, which is the N in 1/N scan.
constexpr int kGroupScan[kGroupCount] = {16, 32};
constexpr int kChainCols = 256;
constexpr int kHalves = 2;
constexpr int kScanRows = 1 << kAddrLines;
constexpr int kColorBits = 4;
constexpr int kLowestBit = 8 - kColorBits;
constexpr unsigned kBaseDelayUs = 4;
// How long the shift clock stays high and low, in ns. 0 means as fast as the GPIO writes allow.
// Override at run time with PANEL_CLOCK_NS=<ns> (sets both), for example: sudo PANEL_CLOCK_NS=10 ./ffmpeg_show
long g_clockHighNs = 0;
long g_clockLowNs = 0;
// Set PANEL_MERGED_WRITE=1 to write data and clock in one step, as panel_test does.
bool g_mergedWrite = false;
// Set PANEL_TIMING=1 to print the shift and on-time of each row every 100 scans.
bool g_timing = false;
// Set PANEL_SPIN_DELAY=1 to time each row's on-time with a busy-wait instead of gpioDelay.
bool g_spinDelay = false;

// Spin iterations per nanosecond, measured once in start(). Reading the clock on every
// edge costs more than the wait itself, so the waits use a calibrated spin instead.
double g_spinsPerNs = 1.0;

void spin(long count) {
    for (volatile long i = 0; i < count; i = i + 1) {
    }
}

void calibrateSpin() {
    constexpr long kCount = 1000000;
    const auto t0 = std::chrono::steady_clock::now();
    spin(kCount);
    const auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t0).count();
    g_spinsPerNs = static_cast<double>(kCount) / static_cast<double>(ns);
}

void waitNs(long ns) {
    if (ns > 0) spin(static_cast<long>(static_cast<double>(ns) * g_spinsPerNs));
}

void busyDelayUs(unsigned us) {
    const auto end = std::chrono::steady_clock::now() + std::chrono::microseconds(us);
    while (std::chrono::steady_clock::now() < end) {
    }
}

// Scan-order pixels: [group][half][row][chain column].
Rgb g_scan[kGroupCount][kHalves][kScanRows][kChainCols];
bool g_running = false;
// Per-channel cap in percent, from display.max_brightness. Set in start().
int g_maxBrightness[3] = {100, 100, 100};

bool fail(std::string* error, const std::string& message) {
    if (error) *error = message;
    return false;
}

// Scales each channel by its percentage, rounding to nearest.
Rgb limitBrightness(Rgb c) {
    return Rgb{static_cast<std::uint8_t>((c.r * g_maxBrightness[0] + 50) / 100),
               static_cast<std::uint8_t>((c.g * g_maxBrightness[1] + 50) / 100),
               static_cast<std::uint8_t>((c.b * g_maxBrightness[2] + 50) / 100)};
}

uint32_t dataPinMask() {
    uint32_t mask = 0;
    for (const GroupPins& p : kGroupPins) {
        for (int pin : {p.r1, p.g1, p.b1, p.r2, p.g2, p.b2}) {
            mask |= 1u << pin;
        }
    }
    return mask;
}

const uint32_t kDataMask = dataPinMask();

void setPin(uint32_t& mask, int pin, int value) {
    if (value) {
        mask |= 1u << pin;
    }
}

// Clock k carries chain column kChainCols-1-k, so narrower chains get blank clocks first.
void shiftClock(int addr, int clock, int bit) {
    const int pos = kChainCols - 1 - clock;
    uint32_t high = 0;
    for (int g = 0; g < kGroupCount; ++g) {
        const GroupPins& p = kGroupPins[g];
        const int row = addr % kGroupScan[g];
        const bool inChain = pos < kGroupCols[g];
        const Rgb top = inChain ? g_scan[g][0][row][pos] : Rgb{0, 0, 0};
        const Rgb bottom = inChain ? g_scan[g][1][row][pos] : Rgb{0, 0, 0};

        setPin(high, p.r1, (top.r >> bit) & 1);
        setPin(high, p.g1, (top.g >> bit) & 1);
        setPin(high, p.b1, (top.b >> bit) & 1);
        setPin(high, p.r2, (bottom.r >> bit) & 1);
        setPin(high, p.g2, (bottom.g >> bit) & 1);
        setPin(high, p.b2, (bottom.b >> bit) & 1);
    }
    const uint32_t clkBit = 1u << kClkPin;
    gpioWrite_Bits_0_31_Clear(kDataMask & ~high);
    if (g_mergedWrite) {
        // Same as panel_test: data and clock change in one register write.
        gpioWrite_Bits_0_31_Set(high | clkBit);
    } else {
        // Data must settle before the clock rises, or the shift registers sample it mid-change.
        gpioWrite_Bits_0_31_Set(high);
        gpioWrite_Bits_0_31_Set(clkBit);
    }
    waitNs(g_clockHighNs);
    gpioWrite_Bits_0_31_Clear(clkBit);
    waitNs(g_clockLowNs);
}

// One binary-coded-modulation pass over every scan address.
void scanOnce() {
    using Clock = std::chrono::steady_clock;
    auto elapsedUs = [](Clock::time_point start) {
        return std::chrono::duration<double, std::micro>(Clock::now() - start).count();
    };
    static double shiftSumUs = 0, shiftMaxUs = 0, onSumUs = 0, onMaxUs = 0;
    static long rowCount = 0;
    static int scanCount = 0;

    for (int bit = 7; bit >= kLowestBit; --bit) {
        for (int addr = 0; addr < kScanRows; ++addr) {
            // Blank before shifting, so the previous row doesn't stay lit while the next row loads.
            gpioWrite(kOePin, 1);
            const auto shiftStart = Clock::now();
            for (int clock = 0; clock < kChainCols; ++clock) {
                shiftClock(addr, clock, bit);
            }
            const double shiftUs = elapsedUs(shiftStart);
            for (int i = 0; i < kAddrLines; ++i) {
                gpioWrite(kAddrPins[i], (addr >> i) & 1);
            }
            gpioWrite(kLatPin, 1);
            gpioWrite(kLatPin, 0);
            gpioWrite(kOePin, 0);
            const unsigned onUs = (1u << (bit - kLowestBit)) * kBaseDelayUs;
            const auto onStart = Clock::now();
            if (g_spinDelay) {
                busyDelayUs(onUs);
            } else {
                gpioDelay(onUs);
            }
            const double onUsMeasured = elapsedUs(onStart);

            shiftSumUs += shiftUs;
            onSumUs += onUsMeasured;
            if (shiftUs > shiftMaxUs) shiftMaxUs = shiftUs;
            if (onUsMeasured > onMaxUs) onMaxUs = onUsMeasured;
            ++rowCount;
        }
    }

    // Blank before returning, so the last row doesn't stay lit while the next frame is copied.
    gpioWrite(kOePin, 1);

    if (g_timing && ++scanCount == 100) {
        std::fprintf(stderr, "rows=%ld shift avg %.1f max %.1f us | on avg %.1f max %.1f us\n",
                     rowCount, shiftSumUs / rowCount, shiftMaxUs, onSumUs / rowCount, onMaxUs);
        shiftSumUs = shiftMaxUs = onSumUs = onMaxUs = 0;
        rowCount = 0;
        scanCount = 0;
    }
}

void blank() {
    gpioWrite(kOePin, 1);
    for (const GroupPins& p : kGroupPins) {
        for (int pin : {p.r1, p.g1, p.b1, p.r2, p.g2, p.b2}) {
            gpioWrite(pin, 0);
        }
    }
}

// Pixel behind a mounted pixel (c, r), with the mounted size w x h.
// Rotation is clockwise, so 90 turns the native top-left corner to the mounted top-right.
void nativePixel(int rotation, int w, int h, int c, int r, int& nc, int& nr) {
    switch (rotation) {
        case 90:
            nc = r;
            nr = w - 1 - c;
            break;
        case 180:
            nc = w - 1 - c;
            nr = h - 1 - r;
            break;
        case 270:
            nc = h - 1 - r;
            nr = c;
            break;
        default:
            nc = c;
            nr = r;
            break;
    }
}

bool validateLayout(std::string* error) {
    for (const Panel& panel : panels()) {
        const std::string where = "panel " + panel.id;
        if (panel.plug < 1 || panel.plug > kGroupCount) {
            return fail(error, where + ": plug must be 1 or 2");
        }
        const int g = panel.plug - 1;
        if (panel.scan != kGroupScan[g]) {
            return fail(error, where + ": scan must be " + std::to_string(kGroupScan[g]) + " on plug " + std::to_string(panel.plug));
        }
        const bool quarterTurn = panel.rotation == 90 || panel.rotation == 270;
        const int nativeW = quarterTurn ? panel.pixel_h : panel.pixel_w;
        const int nativeH = quarterTurn ? panel.pixel_w : panel.pixel_h;
        if (nativeW != kPanelCols || nativeH != 2 * kGroupScan[g]) {
            return fail(error, where + ": native panel must be " + std::to_string(kPanelCols) + "x" +
                                   std::to_string(2 * kGroupScan[g]) + " pixels");
        }
        if (panel.chain_index < 0 || (panel.chain_index + 1) * kPanelCols > kGroupCols[g]) {
            return fail(error, where + ": chain_index is outside plug " + std::to_string(panel.plug) + "'s chain");
        }
    }
    return true;
}

void copyPixelsToScan() {
    std::memset(g_scan, 0, sizeof(g_scan));
    for (const Panel& panel : panels()) {
        const int g = panel.plug - 1;
        const int scan = kGroupScan[g];
        const int offset = panel.chain_index * kPanelCols;
        for (int mr = 0; mr < panel.pixel_h; ++mr) {
            for (int mc = 0; mc < panel.pixel_w; ++mc) {
                const int fc = panel.flip_x ? panel.pixel_w - 1 - mc : mc;
                const int fr = panel.flip_y ? panel.pixel_h - 1 - mr : mr;
                int nc = 0;
                int nr = 0;
                nativePixel(panel.rotation, panel.pixel_w, panel.pixel_h, fc, fr, nc, nr);
                const Rgb c = panel.pixels[static_cast<std::size_t>(mr) * panel.pixel_w + mc];
                g_scan[g][nr / scan][nr % scan][offset + nc] = limitBrightness(c);
            }
        }
    }
}

}  // namespace

bool start(std::string* error) {
    if (g_running) return true;
    if (panels().empty()) return fail(error, "no layout loaded");
    if (!validateLayout(error)) return false;
    const ChannelPercent limit = max_brightness();
    g_maxBrightness[0] = limit.red;
    g_maxBrightness[1] = limit.green;
    g_maxBrightness[2] = limit.blue;
    if (gpioInitialise() < 0) return fail(error, "pigpio init failed (run with sudo on the Pi)");
    calibrateSpin();
    if (const char* merged = std::getenv("PANEL_MERGED_WRITE")) {
        g_mergedWrite = std::atoi(merged) != 0;
    }
    if (std::getenv("PANEL_TIMING")) {
        g_timing = true;
    }
    if (std::getenv("PANEL_SPIN_DELAY")) {
        g_spinDelay = true;
    }
    if (const char* ns = std::getenv("PANEL_CLOCK_NS")) {
        g_clockHighNs = g_clockLowNs = std::atol(ns);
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
    blank();
    g_running = true;
    return true;
}

void stop() {
    if (!g_running) return;
    blank();
    gpioTerminate();
    g_running = false;
}

void latchFrame() {
    if (!g_running) return;
    copyPixelsToScan();
}

void scanFrame() {
    if (!g_running) return;
    scanOnce();
}

void present() {
    latchFrame();
    scanFrame();
}

}  // namespace panel_driver
