#include "panel_driver.h"

#include <algorithm>
#include <fstream>
#include <sstream>

#include "crow/json.h"

namespace panel_driver {

namespace {

std::vector<Panel> g_panels;
double g_width_cm = 0.0;
double g_height_cm = 0.0;
int g_max_brightness[3] = {100, 100, 100};

// Tolerance for floating-point edges. Panel areas are half-open, [start, end).
constexpr double kEdgeEpsilonCm = 1e-9;

bool fail(std::string* error, const std::string& message) {
    if (error) *error = message;
    return false;
}

bool parsePanel(const crow::json::rvalue& p, std::size_t index, Panel& out, std::string* error) {
    const std::string where = "panels[" + std::to_string(index) + "]";
    const char* const requiredKeys[] = {"id", "plug", "chain_index", "pixels", "physical_cm", "rotation", "scan"};
    for (const char* key : requiredKeys) {
        if (!p.has(key)) return fail(error, where + " is missing '" + key + "'");
    }
    const auto& pixels = p["pixels"];
    const auto& physical = p["physical_cm"];
    for (const char* key : {"w", "h"}) {
        if (!pixels.has(key)) return fail(error, where + ".pixels is missing '" + key + "'");
    }
    for (const char* key : {"x", "y", "w", "h"}) {
        if (!physical.has(key)) return fail(error, where + ".physical_cm is missing '" + key + "'");
    }

    out.id = p["id"].s();
    out.plug = p["plug"].i();
    out.chain_index = p["chain_index"].i();
    out.pixel_w = pixels["w"].i();
    out.pixel_h = pixels["h"].i();
    out.x_cm = physical["x"].d();
    out.y_cm = physical["y"].d();
    out.w_cm = physical["w"].d();
    out.h_cm = physical["h"].d();
    out.rotation = p["rotation"].i();
    out.flip_x = p.has("flip_x") && p["flip_x"].b();
    out.flip_y = p.has("flip_y") && p["flip_y"].b();
    out.scan = p["scan"].i();

    if (out.pixel_w <= 0 || out.pixel_h <= 0) return fail(error, where + ": pixel size must be positive");
    if (out.w_cm <= 0.0 || out.h_cm <= 0.0) return fail(error, where + ": physical size must be positive");
    if (out.x_cm < 0.0 || out.y_cm < 0.0) return fail(error, where + ": position must not be negative");
    if (out.rotation != 0 && out.rotation != 90 && out.rotation != 180 && out.rotation != 270) {
        return fail(error, where + ": rotation must be 0, 90, 180 or 270");
    }

    out.pixels.assign(static_cast<std::size_t>(out.pixel_w) * out.pixel_h, Rgb{0, 0, 0});
    return true;
}

}  // namespace

bool load(const std::string& config_path, std::string* error) {
    std::ifstream file(config_path);
    if (!file) return fail(error, "cannot open " + config_path);
    std::stringstream buffer;
    buffer << file.rdbuf();

    const crow::json::rvalue doc = crow::json::load(buffer.str());
    if (doc.error()) return fail(error, "invalid JSON in " + config_path);
    if (!doc.has("panels") || doc["panels"].t() != crow::json::type::List) {
        return fail(error, "config needs a 'panels' list");
    }

    std::vector<Panel> panels;
    const auto& list = doc["panels"];
    for (std::size_t i = 0; i < list.size(); ++i) {
        Panel panel;
        if (!parsePanel(list[i], i, panel, error)) return false;
        panels.push_back(std::move(panel));
    }
    if (panels.empty()) return fail(error, "config has no panels");

    if (!doc.has("display") || !doc["display"].has("max_brightness")) {
        return fail(error, "config needs display.max_brightness");
    }
    const auto& limit = doc["display"]["max_brightness"];
    const char* const channels[] = {"red", "green", "blue"};
    int percent[3] = {0, 0, 0};
    for (int i = 0; i < 3; ++i) {
        if (!limit.has(channels[i])) {
            return fail(error, std::string("display.max_brightness needs ") + channels[i]);
        }
        percent[i] = limit[channels[i]].i();
        if (percent[i] < 0 || percent[i] > 100) {
            return fail(error, std::string("display.max_brightness.") + channels[i] + " must be 0 to 100");
        }
    }

    double width = 0.0;
    double height = 0.0;
    for (const Panel& panel : panels) {
        width = std::max(width, panel.x_cm + panel.w_cm);
        height = std::max(height, panel.y_cm + panel.h_cm);
    }

    g_panels = std::move(panels);
    g_width_cm = width;
    g_height_cm = height;
    for (int i = 0; i < 3; ++i) g_max_brightness[i] = percent[i];
    return true;
}

bool draw(double u, double v, std::uint8_t r, std::uint8_t g, std::uint8_t b) {
    if (!(u >= 0.0 && u <= 1.0 && v >= 0.0 && v <= 1.0)) return false;

    // Keeps u = 1 or v = 1 inside the last panel row/column.
    const double x = std::min(u * g_width_cm, g_width_cm - kEdgeEpsilonCm);
    const double y = std::min(v * g_height_cm, g_height_cm - kEdgeEpsilonCm);
    for (Panel& panel : g_panels) {
        const double local_x = x - panel.x_cm;
        const double local_y = y - panel.y_cm;
        if (local_x < -kEdgeEpsilonCm || local_y < -kEdgeEpsilonCm || local_x >= panel.w_cm || local_y >= panel.h_cm) continue;

        const int col = std::min(static_cast<int>(local_x / panel.w_cm * panel.pixel_w), panel.pixel_w - 1);
        const int row_from_bottom = std::min(static_cast<int>(local_y / panel.h_cm * panel.pixel_h), panel.pixel_h - 1);
        const int row = panel.pixel_h - 1 - row_from_bottom;
        panel.pixels[static_cast<std::size_t>(row) * panel.pixel_w + col] = Rgb{r, g, b};
        return true;
    }
    return false;
}

void clear() {
    for (Panel& panel : g_panels) {
        std::fill(panel.pixels.begin(), panel.pixels.end(), Rgb{0, 0, 0});
    }
}

const std::vector<Panel>& panels() {
    return g_panels;
}

double width_cm() {
    return g_width_cm;
}

double height_cm() {
    return g_height_cm;
}

ChannelPercent max_brightness() {
    return ChannelPercent{g_max_brightness[0], g_max_brightness[1], g_max_brightness[2]};
}

}  // namespace panel_driver
