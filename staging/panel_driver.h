#ifndef PANEL_DRIVER_H
#define PANEL_DRIVER_H

#include <cstdint>
#include <string>
#include <vector>

/**
 * @namespace panel_driver
 * @brief Maps normalized (u, v) draw calls onto the physical LED panels described in a JSON config.
 *
 * The display origin is the bottom-left corner: (0, 0) is bottom-left and (1, 1) is top-right.
 * Gaps between panels have no LEDs, so draw calls that land in a gap are dropped.
 */
namespace panel_driver {

struct Rgb {
    std::uint8_t r, g, b;
};

struct Panel {
    std::string id;
    int plug;
    int chain_index;
    int pixel_w;                    ///< Pixel width as mounted (after rotation).
    int pixel_h;                    ///< Pixel height as mounted (after rotation).
    double x_cm;                    ///< Bottom-left corner on the display.
    double y_cm;
    double w_cm;
    double h_cm;
    int rotation;                   ///< Clockwise degrees the native panel is turned to get the mounted view.
    bool flip_x;                    ///< Mirror the mounted view left-right before rotation handling.
    bool flip_y;                    ///< Mirror the mounted view top-bottom before rotation handling.
    int scan;
    std::vector<Rgb> pixels;        ///< Row-major, row 0 is the top of the panel.
};

/**
 * @brief Loads the panel layout from a JSON file. Replaces any previously loaded layout.
 * @param config_path Path to the JSON config.
 * @param error Receives a message on failure. May be null.
 * @return true on success.
 */
bool load(const std::string& config_path, std::string* error = nullptr);

/**
 * @brief Lights the LED at a normalized display position.
 * @param u Horizontal position, 0 (left) to 1 (right).
 * @param v Vertical position, 0 (bottom) to 1 (top).
 * @return false if (u, v) is outside [0, 1], lands in a gap, or no layout is loaded.
 */
bool draw(double u, double v, std::uint8_t r, std::uint8_t g, std::uint8_t b);

/** @brief Sets every panel pixel to black. */
void clear();

/** @brief Panels of the loaded layout, in config order. */
const std::vector<Panel>& panels();

/** @brief Per-channel brightness cap in percent, 0 (off) to 100 (full). */
struct ChannelPercent {
    int red;
    int green;
    int blue;
};

/** @brief Per-channel brightness cap from the config's display.max_brightness. */
ChannelPercent max_brightness();

/** @brief Full display width in cm. */
double width_cm();

/** @brief Full display height in cm. */
double height_cm();

/**
 * @brief Takes over the GPIO pins and starts driving the panels. Needs root on the Pi.
 * @param error Receives a message on failure. May be null.
 * @return true on success. Requires a layout loaded with load().
 */
bool start(std::string* error = nullptr);

/** @brief Blanks the panels and releases the GPIO pins. Safe to call when not started. */
void stop();

/**
 * @brief Copies the current pixels into the scan buffer. Call while no draw() is running.
 * Does nothing unless start() succeeded.
 */
void latchFrame();

/**
 * @brief Scans the latched frame onto the panels once. Call in a loop to keep the display lit.
 * Only reads the scan buffer, so draw() may run at the same time after latchFrame() returns.
 * Does nothing unless start() succeeded.
 */
void scanFrame();

/** @brief latchFrame() followed by scanFrame(). */
void present();

}  // namespace panel_driver

#endif  // PANEL_DRIVER_H
