/*
 * HUB75 panel configuration probe.
 *
 * Drives the panels directly through pigpio. It does not use simple_hub75,
 * so every layout assumption is visible in this file.
 *
 * Each board plug drives one serial chain:
 *   group 1 (plug 1): 4x 32x64 panels, rotated to 64 high, in series.
 *                     256 columns, 1/16 scan (16 addresses per half, E unused).
 *   group 2 (plug 2): 2x 64x64 panels in series. 128 columns, 1/32 scan.
 *   group 3 (plug 3): unused.
 *
 * Scan addresses 0..31 use E on GPIO 15. The 1/16 chain ignores E, so its
 * rows repeat for addresses 16..31 and stay lit on every scan step.
 *
 * Usage: sudo ./panel_test [all|groups|colors|rows|panels|columns|checker]
 */

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <string>

extern "C" {
#include <pigpio.h>
}

namespace {

struct Rgb {
    uint8_t r, g, b;
};

struct NamedColor {
    const char* name;
    Rgb rgb;
};

// BCM pins, same wiring as testing/panel/hub75/simple_hub75.c.
struct GroupPins {
    int r1, g1, b1, r2, g2, b2;
};

constexpr int kGroupCount = 3;
constexpr GroupPins kGroupPins[kGroupCount] = {
    {11, 27, 7, 8, 9, 10},
    {12, 5, 6, 19, 13, 20},
    {14, 2, 3, 26, 16, 21},
};
constexpr int kAddrLines = 5;
constexpr int kAddrPins[kAddrLines] = {22, 23, 24, 25, 15};  // A, B, C, D, E
constexpr int kClkPin = 17;
constexpr int kLatPin = 4;
constexpr int kOePin = 18;

constexpr int kPanelCols = 64;
constexpr int kGroupCols[kGroupCount] = {256, 128, 0};
constexpr int kGroupRows[kGroupCount] = {16, 32, 0};  // rows per half, from scan rate
constexpr int kChainCols = 256;                       // longest chain, shared shift length

constexpr int kHalves = 2;
constexpr int kScanRows = 1 << kAddrLines;
constexpr int kColorBits = 4;
constexpr int kLowestBit = 8 - kColorBits;
constexpr unsigned kBaseDelayUs = 4;
// Caps every channel, 0 (off) to 255 (full). Lower it if the supply sags.
constexpr int kMaxBrightness = 128;

constexpr Rgb kBlack{0, 0, 0};
constexpr Rgb kRed{255, 0, 0};
constexpr Rgb kGreen{0, 255, 0};
constexpr Rgb kBlue{0, 0, 255};
constexpr Rgb kWhite{255, 255, 255};

constexpr NamedColor kLaneColors[] = {
    {"red", {255, 0, 0}},      {"green", {0, 255, 0}},     {"blue", {0, 0, 255}},
    {"yellow", {255, 255, 0}}, {"magenta", {255, 0, 255}}, {"cyan", {0, 255, 255}},
};

// Physical row storage per group. Only the first kGroupRows[g] rows are used.
Rgb g_frame[kGroupCount][kHalves][kScanRows][kChainCols];

Rgb limitBrightness(Rgb c) {
    return Rgb{static_cast<uint8_t>(c.r * kMaxBrightness / 255),
               static_cast<uint8_t>(c.g * kMaxBrightness / 255),
               static_cast<uint8_t>(c.b * kMaxBrightness / 255)};
}

void clearFrame() {
    std::memset(g_frame, 0, sizeof(g_frame));
}

void fillLane(int group, int half, Rgb color) {
    for (int row = 0; row < kGroupRows[group]; ++row) {
        for (int col = 0; col < kGroupCols[group]; ++col) {
            g_frame[group][half][row][col] = color;
        }
    }
}

void fillPanel(int group, int panel, Rgb color) {
    for (int half = 0; half < kHalves; ++half) {
        for (int row = 0; row < kGroupRows[group]; ++row) {
            for (int col = panel * kPanelCols; col < (panel + 1) * kPanelCols; ++col) {
                g_frame[group][half][row][col] = color;
            }
        }
    }
}

// Pins of every group's data lines, as one mask for bulk writes.
uint32_t dataPinMask() {
    uint32_t mask = 0;
    for (const GroupPins& p : kGroupPins) {
        for (int pin : {p.r1, p.g1, p.b1, p.r2, p.g2, p.b2}) {
            mask |= 1u << pin;
        }
    }
    return mask;
}

void setPin(uint32_t& mask, int pin, int value) {
    if (value) {
        mask |= 1u << pin;
    }
}

// Clock k carries chain position kChainCols-1-k, so chain position p ends up
// holding pixel p. Narrower chains get blank clocks first and data at the end.
void shiftClock(int addr, int clock, int bit) {
    const int pos = kChainCols - 1 - clock;
    uint32_t high = 0;
    for (int g = 0; g < kGroupCount; ++g) {
        const GroupPins& p = kGroupPins[g];
        const int row = addr % kGroupRows[g];
        const bool inChain = pos < kGroupCols[g];
        const Rgb top = inChain ? limitBrightness(g_frame[g][0][row][pos]) : kBlack;
        const Rgb bottom = inChain ? limitBrightness(g_frame[g][1][row][pos]) : kBlack;

        setPin(high, p.r1, (top.r >> bit) & 1);
        setPin(high, p.g1, (top.g >> bit) & 1);
        setPin(high, p.b1, (top.b >> bit) & 1);
        setPin(high, p.r2, (bottom.r >> bit) & 1);
        setPin(high, p.g2, (bottom.g >> bit) & 1);
        setPin(high, p.b2, (bottom.b >> bit) & 1);
    }
    const uint32_t clkBit = 1u << kClkPin;
    gpioWrite_Bits_0_31_Clear(dataPinMask() & ~high);
    gpioWrite_Bits_0_31_Set(high | clkBit);
    gpioWrite_Bits_0_31_Clear(clkBit);
}

// One full binary-coded-modulation pass over every scan address.
void scanFrame() {
    for (int bit = 7; bit >= kLowestBit; --bit) {
        for (int addr = 0; addr < kScanRows; ++addr) {
            for (int clock = 0; clock < kChainCols; ++clock) {
                shiftClock(addr, clock, bit);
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

void showFor(double seconds) {
    const auto end = std::chrono::steady_clock::now() +
                     std::chrono::duration<double>(seconds);
    while (std::chrono::steady_clock::now() < end) {
        scanFrame();
    }
}

class Hardware {
public:
    Hardware() {
        if (gpioInitialise() < 0) {
            std::fprintf(stderr, "pigpio init failed (run with sudo on the Pi)\n");
            std::exit(1);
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
    }

    ~Hardware() {
        blank();
        gpioTerminate();
    }

private:
    static void blank() {
        gpioWrite(kOePin, 1);
        for (const GroupPins& p : kGroupPins) {
            for (int pin : {p.r1, p.g1, p.b1, p.r2, p.g2, p.b2}) {
                gpioWrite(pin, 0);
            }
        }
    }
};

void testGroups() {
    std::printf("\n=== groups: each group/half in its own colour (2 s each) ===\n");
    for (int g = 0; g < kGroupCount; ++g) {
        if (kGroupCols[g] == 0) continue;
        for (int h = 0; h < kHalves; ++h) {
            const NamedColor& color = kLaneColors[(g * kHalves + h) % 6];
            const GroupPins& p = kGroupPins[g];
            const int r = h == 0 ? p.r1 : p.r2;
            const int gr = h == 0 ? p.g1 : p.g2;
            const int b = h == 0 ? p.b1 : p.b2;
            clearFrame();
            fillLane(g, h, color.rgb);
            std::printf("group %d half %d (R=%d G=%d B=%d): %s\n", g + 1, h, r, gr, b, color.name);
            showFor(2.0);
        }
    }
}

void testColors() {
    std::printf("\n=== colors: every lane shows one channel at a time (2 s each) ===\n");
    const NamedColor channels[] = {{"red", kRed}, {"green", kGreen}, {"blue", kBlue}};
    for (const NamedColor& channel : channels) {
        clearFrame();
        for (int g = 0; g < kGroupCount; ++g) {
            for (int h = 0; h < kHalves; ++h) {
                fillLane(g, h, channel.rgb);
            }
        }
        std::printf("%s\n", channel.name);
        showFor(2.0);
    }
}

void testRows() {
    std::printf("\n=== rows: scan address 0..31, half 0 red, half 1 blue (0.5 s each) ===\n");
    for (int addr = 0; addr < kScanRows; ++addr) {
        clearFrame();
        for (int g = 0; g < kGroupCount; ++g) {
            if (kGroupCols[g] == 0) continue;
            const int row = addr % kGroupRows[g];
            for (int col = 0; col < kGroupCols[g]; ++col) {
                g_frame[g][0][row][col] = kRed;
                g_frame[g][1][row][col] = kBlue;
            }
        }
        std::printf("address %2d: group 1 row %2d, group 2 row %2d\n",
                    addr, addr % kGroupRows[0], addr % kGroupRows[1]);
        showFor(0.5);
    }
}

void testPanels() {
    std::printf("\n=== panels: one 64-column panel at a time, in chain order (1.5 s each) ===\n");
    const NamedColor palette[] = {{"red", kRed}, {"green", kGreen}, {"blue", kBlue},
                                  {"yellow", {255, 255, 0}}};
    for (int g = 0; g < kGroupCount; ++g) {
        const int panels = kGroupCols[g] / kPanelCols;
        for (int i = 0; i < panels; ++i) {
            const NamedColor& color = palette[i % 4];
            clearFrame();
            fillPanel(g, i, color.rgb);
            std::printf("group %d panel %d (chain columns %3d..%3d): %s\n", g + 1, i + 1,
                        i * kPanelCols, (i + 1) * kPanelCols - 1, color.name);
            showFor(1.5);
        }
    }
}

void testColumns() {
    std::printf("\n=== columns: every 8th column white, first column red, last column green (4 s) ===\n");
    clearFrame();
    for (int g = 0; g < kGroupCount; ++g) {
        const int width = kGroupCols[g];
        if (width == 0) continue;
        for (int h = 0; h < kHalves; ++h) {
            for (int row = 0; row < kGroupRows[g]; ++row) {
                for (int col = 0; col < width; col += 8) {
                    g_frame[g][h][row][col] = kWhite;
                }
                g_frame[g][h][row][0] = kRed;
                g_frame[g][h][row][width - 1] = kGreen;
            }
        }
    }
    showFor(4.0);
}

void testChecker() {
    std::printf("\n=== checker: white checkerboard on every lane (3 s) ===\n");
    clearFrame();
    for (int g = 0; g < kGroupCount; ++g) {
        for (int h = 0; h < kHalves; ++h) {
            for (int row = 0; row < kGroupRows[g]; ++row) {
                for (int col = 0; col < kGroupCols[g]; ++col) {
                    if ((row + col) % 2 == 0) {
                        g_frame[g][h][row][col] = kWhite;
                    }
                }
            }
        }
    }
    showFor(3.0);
}

void printUsage(const char* prog) {
    std::fprintf(stderr,
                 "Usage: sudo %s [all|groups|colors|rows|panels|columns|checker]\n", prog);
}

}  // namespace

int main(int argc, char** argv) {
    std::string mode = "all";
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "all" || arg == "groups" || arg == "colors" || arg == "rows" ||
            arg == "panels" || arg == "columns" || arg == "checker") {
            mode = arg;
        } else {
            printUsage(argv[0]);
            return 2;
        }
    }

    Hardware hardware;
    std::printf("Probe: groups=%d halves=%d scan addresses=%d chain=%d cols\n",
                kGroupCount, kHalves, kScanRows, kChainCols);

    const bool all = mode == "all";
    if (all || mode == "groups") testGroups();
    if (all || mode == "colors") testColors();
    if (all || mode == "rows") testRows();
    if (all || mode == "panels") testPanels();
    if (all || mode == "columns") testColumns();
    if (all || mode == "checker") testChecker();

    std::printf("\nDone.\n");
    return 0;
}
