/*
 * Checks panel_driver mapping against panels.json. Needs no hardware.
 *
 * Build from staging/:
 *   g++ -std=c++17 -Wall -Wextra -Ithird_party/crow \
 *       panel_driver.cpp panel_driver_test.cpp -o panel_driver_test
 * Run:
 *   ./panel_driver_test [panels.json]
 */

#include <cmath>
#include <cstdio>
#include <string>

#include "panel_driver.h"

namespace {

int failures = 0;

void check(bool condition, const char* what) {
    std::printf("%s: %s\n", condition ? "ok  " : "FAIL", what);
    if (!condition) ++failures;
}

bool isWhite(const panel_driver::Panel& panel, int col, int row) {
    const panel_driver::Rgb& p = panel.pixels[static_cast<std::size_t>(row) * panel.pixel_w + col];
    return p.r == 255 && p.g == 255 && p.b == 255;
}

int litCount() {
    int lit = 0;
    for (const panel_driver::Panel& panel : panel_driver::panels()) {
        for (const panel_driver::Rgb& p : panel.pixels) {
            if (p.r || p.g || p.b) ++lit;
        }
    }
    return lit;
}

}  // namespace

int main(int argc, char** argv) {
    const std::string config = argc > 1 ? argv[1] : "panels.json";
    std::string error;
    if (!panel_driver::load(config, &error)) {
        std::printf("FAIL: load: %s\n", error.c_str());
        return 1;
    }

    const auto& panels = panel_driver::panels();
    check(panels.size() == 6, "six panels loaded");
    check(std::fabs(panel_driver::width_cm() - 51.2) < 1e-9, "width is 51.2 cm");
    check(std::fabs(panel_driver::height_cm() - 44.8) < 1e-9, "height is 44.8 cm");
    check(panel_driver::max_brightness().red == 100, "red cap is 100 percent");
    check(panel_driver::max_brightness().green == 70, "green cap is 70 percent");
    check(panel_driver::max_brightness().blue == 50, "blue cap is 50 percent");

    check(!panel_driver::draw(-0.1, 0.5, 255, 255, 255), "u below 0 is rejected");
    check(!panel_driver::draw(0.5, 1.01, 255, 255, 255), "v above 1 is rejected");
    check(litCount() == 0, "rejected calls light nothing");

    // Bottom-left corner: bottom-left pixel of r1_p0 (row 63, col 0 of a 32x64 panel).
    check(panel_driver::draw(0.0, 0.0, 255, 255, 255), "(0,0) is accepted");
    check(isWhite(panels[0], 0, 63), "(0,0) lights bottom-left pixel of r1_p0");
    panel_driver::clear();

    // Top-right corner: top-right pixel of r2_p1 (row 0, col 63 of a 64x64 panel).
    check(panel_driver::draw(1.0, 1.0, 255, 255, 255), "(1,1) is accepted");
    check(isWhite(panels[5], 63, 0), "(1,1) lights top-right pixel of r2_p1");
    panel_driver::clear();

    // x = 25.6 cm, y = 35.84 cm: inside the 12.8 cm gap of the top row.
    check(!panel_driver::draw(0.5, 0.8, 255, 255, 255), "point in top-row gap is dropped");
    check(litCount() == 0, "gap point lights nothing");

    // x = 25.6 cm, y = 13.44 cm: first column of r1_p2, 33 rows up from its bottom, so row 30.
    check(panel_driver::draw(0.5, 0.3, 255, 255, 255), "point on bottom row is accepted");
    check(isWhite(panels[2], 0, 30) && litCount() == 1, "lights only r1_p2 pixel (col 0, row 30)");
    panel_driver::clear();

    std::printf("%s (%d failure%s)\n", failures ? "FAILED" : "PASSED", failures, failures == 1 ? "" : "s");
    return failures ? 1 : 0;
}
