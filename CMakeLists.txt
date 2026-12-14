cmake_minimum_required(VERSION 3.23)

project(LED_Matrix C CXX)

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${PROJECT_SOURCE_DIR}/build)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_BUILD_TYPE Debug)

find_package(SDL2 REQUIRED)
include_directories(LED_Matrix ${SDL2_INCLUDE_DIRS})
find_package(Freetype REQUIRED)
include_directories(LED_Matrix ${FREETYPE_INCLUDE_DIR_freetype2})
include_directories(LED_Matrix ${FREETYPE_INCLUDE_DIR_ft2build})


add_definitions(-DLOG_LEVEL=0)
add_definitions(-DWITH_GZFILEOP)
add_definitions(-DFAST_OBJ_IMPLEMENTATION)

add_executable( LED_Matrix )

target_sources( LED_Matrix
    PRIVATE
        src/main.cpp
        src/games/MainMenu.cpp
        src/games/Pong.cpp
        src/games/SpaceAdventure.cpp
        src/games/Territory.cpp
        src/display/Image.cpp
        src/display/drivers/Stdout.cpp
        src/display/drivers/Sdl.cpp
        src/utils/geometry.cpp
        src/utils/colors.cpp
        src/utils/Config.cpp
        src/utils/Object3D.cpp
        src/network/Network.cpp
        src/network/Player.cpp
        include/logger/logger.cpp
        include/fast_obj/fast_obj.c
)

target_include_directories( LED_Matrix
    PRIVATE
        include/logger
        include/crow
        include/fast_obj
)

target_link_libraries( LED_Matrix ${SDL2_LIBRARIES} )
target_link_libraries( LED_Matrix ${FREETYPE_LIBRARIES} )

# JoyIt needs pigpio, which only exists on the Raspberry Pi. Without it the
# JoyIt driver is left out and the other drivers still build.
find_path( PIGPIO_INCLUDE_DIR pigpio.h )
find_library( PIGPIO_LIBRARY pigpio )
if ( PIGPIO_INCLUDE_DIR AND PIGPIO_LIBRARY )
    message( STATUS "pigpio found, building JoyIt driver" )
    target_sources( LED_Matrix
        PRIVATE
            src/display/drivers/JoyIt.cpp
            src/display/drivers/panel_driver.cpp
            src/display/drivers/panel_driver_hw.cpp
    )
    target_include_directories( LED_Matrix PRIVATE ${PIGPIO_INCLUDE_DIR} )
    find_package( Threads REQUIRED )
    target_link_libraries( LED_Matrix ${PIGPIO_LIBRARY} Threads::Threads rt )
    target_compile_definitions( LED_Matrix PRIVATE WITH_JOYIT )
else ()
    message( STATUS "pigpio not found, JoyIt driver disabled" )
endif ()
