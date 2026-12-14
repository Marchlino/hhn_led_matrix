#pragma once
#include <mutex>

#include "Game.hpp"
#include "../utils/geometry.hpp"


/**
 * @struct Territory_Player
 * @brief A player of Territory: its head on the grid, direction and trail.
 */
typedef struct {

    Player* player;
    int id;
    int color;
    int x, y;
    int direction;
    int next_direction;
    std::vector<int> trail;
    bool alive;
    int respawn_timer;

} Territory_Player;


/**
 * @struct Territory_Explosion
 * @brief Small ring effect shown where a player died.
 */
typedef struct {

    Vec2 position;
    float radius;

} Territory_Explosion;


/**
 * @class Territory
 * @brief Grid based territory capture game. Leave your zone to draw a trail,
 * come back to claim everything it encloses. Anyone crossing your trail kills you.
 */
class Territory: public Game {

    private:

        std::vector<Territory_Player*> _players;
        std::vector<int> _cells;
        std::vector<int> _trails;
        std::vector<Territory_Explosion> _explosions;
        int _next_id = 0;
        uint_fast32_t _frame = 0;
        std::mutex _mutex;

        int _getPlayerIndex( Player* );
        Territory_Player* _getPlayerById( int id );
        int _freeColor();
        void _spawn( Territory_Player* );
        void _kill( Territory_Player* );
        void _clearPlayer( Territory_Player* );
        void _capture( Territory_Player* );
        void _step();

    public:

        Territory();
        ~Territory();
        bool addPlayer( Player* ) override;
        bool removePlayer( Player* ) override;
        bool updatePlayer( Player* , std::vector<Value> ) override;
        bool isRunning() override;
        bool render( Image* i ) override;
        bool update() override;
        bool reset() override;
        int getControllerType() override;
        std::string getName() override;

};
