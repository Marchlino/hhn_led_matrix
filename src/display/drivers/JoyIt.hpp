#pragma once
#include "../Display.hpp"
#include "../../utils/Config.hpp"
#include <atomic>
#include <cstdint>
#include <mutex>
#include <thread>
#include <vector>


/**
 * @class JoyIt
 * @brief Display driver for HUB75 LED panels wired through pigpio.
 * Loads the panel layout from the file named by the panel_config key, then
 * samples the Image at each LED centre and sends the colours to the panels.
 * The panels are scanned continuously on a background thread.
 */
class JoyIt : public Display {

    private:

        bool _panels_ok;
        std::mutex _mutex;
        std::atomic<bool> _running;
        std::thread _refresh;

        struct Sample {
            double u, v;
            std::uint8_t r, g, b;
        };
        std::vector<Sample> _samples;

        void refreshLoop();

    public:

        JoyIt(  Config* conf  );
        ~JoyIt();
        bool display(Image* img) override;

};
