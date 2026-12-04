#include "JoyIt.hpp"
#include "panel_driver.h"
#include "logger.h"
#include <chrono>
#include <cmath>
#include <cstdint>
#include <string>


JoyIt::JoyIt( Config* conf ) {

    this->_panels_ok = false;

    const std::string config_path = conf->get("panel_config");
    if ( config_path.empty() ) {
        logger(3, "JoyIt: missing panel_config key");
        return;
    }

    std::string error;
    if ( !panel_driver::load( config_path, &error ) || !panel_driver::start( &error ) ) {
        logger(3, ("JoyIt: " + error).c_str());
        return;
    }

    this->_panels_ok = true;
    this->_running = true;
    this->_refresh = std::thread( &JoyIt::refreshLoop, this );
}

JoyIt::~JoyIt() {

    this->_running = false;
    if ( this->_refresh.joinable() ) this->_refresh.join();
    panel_driver::stop();

}

void JoyIt::refreshLoop() {

    using Clock = std::chrono::steady_clock;
    auto window_start = Clock::now();
    int scans = 0;
    long long longest_us = 0;

    while ( this->_running ) {
        {
            std::lock_guard<std::mutex> lock( this->_mutex );
            panel_driver::latchFrame();
        }
        const auto scan_start = Clock::now();
        panel_driver::scanFrame();
        const auto scan_us = std::chrono::duration_cast<std::chrono::microseconds>( Clock::now() - scan_start ).count();

        scans++;
        if ( scan_us > longest_us ) longest_us = scan_us;

        const auto now = Clock::now();
        if ( now - window_start >= std::chrono::seconds( 1 ) ) {
            logger( 0, ( "JoyIt: " + std::to_string( scans ) + " scans/s, longest scan " + std::to_string( longest_us ) + " us" ).c_str() );
            scans = 0;
            longest_us = 0;
            window_start = now;
        }
    }

}

bool JoyIt::display( Image* img ) {

    if ( !this->_panels_ok ) return false;

    const double width = panel_driver::width_cm();
    const double height = panel_driver::height_cm();
    const double ux = img->weigthUnit();
    const double uy = img->heigthUnit();

    // Sample without the lock, so the refresh thread isn't kept waiting while the image is read.
    this->_samples.clear();
    for ( const panel_driver::Panel& panel : panel_driver::panels() ) {
        for ( int row = 0; row < panel.pixel_h; row++ ) {
            for ( int col = 0; col < panel.pixel_w; col++ ) {

                // LED centre in cm, with y measured upwards from the bottom of the wall.
                const double x = panel.x_cm + ( col + 0.5 ) * panel.w_cm / panel.pixel_w;
                const double y = panel.y_cm + ( panel.pixel_h - row - 0.5 ) * panel.h_cm / panel.pixel_h;
                const double u = x / width;
                const double v = y / height;

                // Pick the frame pixel in double precision, then sample its centre.
                // Image rows start at the top, so v = 0 (bottom) becomes 1 - v.
                const int fx = static_cast<int>( std::floor( u / ux ) );
                const int fy = static_cast<int>( std::floor( ( 1.0 - v ) / uy ) );
                const RGB c = img->getPixelInView( static_cast<float>( ( fx + 0.5 ) * ux ),
                                                   static_cast<float>( ( fy + 0.5 ) * uy ) );
                this->_samples.push_back( Sample{ u, v,
                                                  static_cast<std::uint8_t>( c & 0xFF ),
                                                  static_cast<std::uint8_t>( ( c >> 8 ) & 0xFF ),
                                                  static_cast<std::uint8_t>( ( c >> 16 ) & 0xFF ) } );
            }
        }
    }

    std::lock_guard<std::mutex> lock( this->_mutex );
    for ( const Sample& s : this->_samples )
        panel_driver::draw( s.u, s.v, s.r, s.g, s.b );

    return true;

}



