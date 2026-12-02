/*
 * Test patterns for panel_driver. Each test is a named entry in kTests, so
 * more can be appended as the test suite grows.
 *   panels  Fills each panel with a palette colour and white outer edges.
 *           The gap between top-row panels stays dark.
 *   labels  Draws the panel's number (its config order, 1-based) in white on
 *           each panel, with a dim blue border, and prints the number-to-id
 *           mapping. Glyph orientation shows any flip or rotation.
 *
 * Build on the Pi:
 *   g++ -std=c++17 -O2 -Wall -Wextra -Ithird_party/crow panel_driver.cpp panel_driver_hw.cpp panel_driver_demo.cpp -lpigpio -lpthread -lrt -o panel_driver_demo
 * Run: sudo ./panel_driver_demo [test] [seconds]   (test defaults to panels, seconds to 10)
 */

#include <algorithm>
#include <chrono>
#include <csignal>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>

#include "panel_driver.h"

namespace {

volatile std::sig_atomic_t g_stop = 0;

void onSignal(int) {
    g_stop = 1;
}

// 5x7 glyphs, one byte per row from top to bottom. Bit 4 is the left column.
struct Glyph {
    char ch;
    std::uint8_t rows[7];
};

constexpr Glyph kGlyphs[] = {
    {'0', {0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E}},
    {'1', {0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E}},
    {'2', {0x0E, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1F}},
    {'3', {0x1F, 0x02, 0x04, 0x02, 0x01, 0x11, 0x0E}},
    {'4', {0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02}},
    {'5', {0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E}},
    {'6', {0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E}},
    {'7', {0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08}},
    {'8', {0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E}},
    {'9', {0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C}},
    {'F', {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10}},
    {'L', {0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F}},
    {'R', {0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11}},
    {'U', {0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E}},
};

const Glyph* findGlyph(char ch) {
    for (const Glyph& g : kGlyphs) {
        if (g.ch == ch) return &g;
    }
    return nullptr;
}

// Sets the LED at (col, row) of a panel, with row 0 at the top of that panel.
void setPixel(const panel_driver::Panel& p, int col, int row, panel_driver::Rgb c) {
    const double x = p.x_cm + (col + 0.5) * p.w_cm / p.pixel_w;
    const double y = p.y_cm + (p.pixel_h - row - 0.5) * p.h_cm / p.pixel_h;
    panel_driver::draw(x / panel_driver::width_cm(), y / panel_driver::height_cm(), c.r, c.g, c.b);
}

void testPanels() {
    const panel_driver::Rgb white{255, 255, 255};
    const panel_driver::Rgb palette[] = {
        {255, 0, 0}, {0, 255, 0}, {0, 0, 255}, {255, 255, 0}, {255, 0, 255}, {0, 255, 255},
    };
    const auto& panels = panel_driver::panels();
    for (std::size_t i = 0; i < panels.size(); ++i) {
        const panel_driver::Panel& p = panels[i];
        const panel_driver::Rgb fill = palette[i % 6];
        for (int row = 0; row < p.pixel_h; ++row) {
            for (int col = 0; col < p.pixel_w; ++col) {
                const bool edge = row == 0 || row == p.pixel_h - 1 || col == 0 || col == p.pixel_w - 1;
                setPixel(p, col, row, edge ? white : fill);
            }
        }
    }
}

void testLabels() {
    const panel_driver::Rgb white{255, 255, 255};
    const panel_driver::Rgb border{0, 0, 40};
    const auto& panels = panel_driver::panels();
    for (std::size_t i = 0; i < panels.size(); ++i) {
        const panel_driver::Panel& p = panels[i];
        std::printf("%zu = %s\n", i + 1, p.id.c_str());

        for (int row = 0; row < p.pixel_h; ++row) {
            for (int col = 0; col < p.pixel_w; ++col) {
                const bool edge = row == 0 || row == p.pixel_h - 1 || col == 0 || col == p.pixel_w - 1;
                if (edge) setPixel(p, col, row, border);
            }
        }

        // Largest scale that keeps the glyph within about 60% of the panel.
        const char label = static_cast<char>('0' + (i + 1) % 10);
        const Glyph* glyph = findGlyph(label);
        if (!glyph) continue;
        const int scale = std::max(1, std::min(p.pixel_w * 6 / 10 / 5, p.pixel_h * 6 / 10 / 7));
        const int originCol = (p.pixel_w - 5 * scale) / 2;
        const int originRow = (p.pixel_h - 7 * scale) / 2;
        for (int r = 0; r < 7 * scale; ++r) {
            for (int c = 0; c < 5 * scale; ++c) {
                if ((glyph->rows[r / scale] >> (4 - c / scale)) & 1) {
                    setPixel(p, originCol + c, originRow + r, white);
                }
            }
        }
    }
}

struct Test {
    const char* name;
    void (*run)();
    const char* description;
};

constexpr Test kTests[] = {
    {"panels", testPanels, "palette fill with white edges, one colour per panel"},
    {"labels", testLabels, "panel number on each panel, with id mapping printed"},
};

}  // namespace

int main(int argc, char** argv) {
    const std::string name = argc > 1 ? argv[1] : "panels";
    const double seconds = argc > 2 ? std::atof(argv[2]) : 10.0;

    const Test* test = nullptr;
    for (const Test& t : kTests) {
        if (name == t.name) test = &t;
    }
    if (!test) {
        std::fprintf(stderr, "Usage: sudo %s [test] [seconds]\nTests:\n", argv[0]);
        for (const Test& t : kTests) std::fprintf(stderr, "  %-8s %s\n", t.name, t.description);
        return 2;
    }

    std::string error;
    if (!panel_driver::load("panels.json", &error)) {
        std::fprintf(stderr, "load failed: %s\n", error.c_str());
        return 1;
    }
    if (!panel_driver::start(&error)) {
        std::fprintf(stderr, "start failed: %s\n", error.c_str());
        return 1;
    }
    std::signal(SIGINT, onSignal);
    std::signal(SIGTERM, onSignal);

    panel_driver::clear();
    test->run();

    const auto end = std::chrono::steady_clock::now() + std::chrono::duration<double>(seconds);
    while (std::chrono::steady_clock::now() < end && !g_stop) {
        panel_driver::present();
    }

    panel_driver::stop();
    return 0;
}
