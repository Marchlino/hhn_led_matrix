#include <chrono>
#include "logger.h"

#include "games/Game.hpp"
#include "games/MainMenu.hpp"
#include "games/Pong.hpp"
#include "games/SpaceAdventure.hpp"
#include "games/Territory.hpp"
#include "display/Image.hpp"
#include "display/Display.hpp"
#include "display/drivers/Sdl.hpp"
#include "display/drivers/Stdout.hpp"
#ifdef WITH_JOYIT
#include "display/drivers/JoyIt.hpp"
#endif
#include "utils/Config.hpp"
#include "network/Network.hpp"


bool end_program = false;
void endProgram(int sig) {
    end_program = true;
}


int main( int argc, char** argv ) {

    if ( argc != 2 ) {

        logger( 3, "Missing parameters: [exe] <config file>" );
        return 1;

    }

    Config* conf = new Config();
    if ( conf->parse( argv[1] ) ) return 1;

    std::string font_path = conf->get("font_path");

    logger( 0, "-- LED Matrix Start --" );

    std::vector<Game*> games = { new Pong( conf ), new SpaceAdventure(), new Territory() };

    logger( 0, "- Loaded games" );

    MainMenu* menu = new MainMenu( games );

    logger( 0, "- Loaded Main Menu" );

    Image* screen = new Image( std::stoi( conf->get("matrix_x_size") ), std::stoi( conf->get("matrix_y_size") ) );
    screen->loadFont( font_path );

    logger( 0, "- Loaded Image (screen)" );

    Display* display;
    if ( conf->get("driver") == "sdl" )
        display = new Sdl( conf );
    else if ( conf->get("driver") == "stdout" )
        display = new Stdout();
#ifdef WITH_JOYIT
    else if ( conf->get("driver") == "joyit" )
        display = new JoyIt( conf );
#endif
    else {
        logger( 3, "Unknown or unavailable driver (sdl, stdout, joyit)" );
        return 1;
    }

    logger( 0, "- Loaded Display" );

    Network* server = new Network( conf, menu );
    server->init();
    server->run();
    signal(SIGINT, endProgram);

    logger( 0, "- Server loaded & Running" );

    logger( 0, "-- LED Matrix loaded --" );

    using Clock = std::chrono::steady_clock;
    constexpr auto frame_time = std::chrono::nanoseconds(1'000'000'000 / 30);

    auto next_frame = Clock::now();

    while ( true ) {

        menu->update();
        menu->render( screen );
        server->sync();

        if ( !display->display( screen ) || end_program )
            break;

        next_frame += frame_time;

        auto now = Clock::now();
        if ( next_frame < now )
            next_frame = now;

        std::this_thread::sleep_until( next_frame );
    }

    delete server;
    delete display;
    delete menu;
    for ( Game* g : games )
        delete g;
    delete screen;
    delete conf;
    return 0;

}
