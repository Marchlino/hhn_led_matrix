#include <cstdlib>
#include <ctime>
#include <queue>

#include "Territory.hpp"
#include "../network/Player.hpp"
#include "logger.h"


namespace {

    const int GRID = 64;
    const int STEP_FRAMES = 3;
    const int RESPAWN_FRAMES = 60;
    const int SPAWN_RADIUS = 2;
    const float EXPLOSION_START_RADIUS = 0.01;
    const float EXPLOSION_MAX_RADIUS = 0.12;
    const float EXPLOSION_GROWTH = 1.2;
    const float EXPLOSION_THICKNESS = 0.015;

    const int DX[4] = { 0, 1, 0, -1 };
    const int DY[4] = { -1, 0, 1, 0 };

    const int PALETTE_SIZE = 8;
    const uint8_t PALETTE[PALETTE_SIZE][3] = {
        { 230, 50, 60 },
        { 40, 120, 240 },
        { 60, 200, 80 },
        { 245, 200, 30 },
        { 170, 70, 220 },
        { 30, 200, 200 },
        { 245, 120, 30 },
        { 240, 90, 170 },
    };

    RGB paletteColor( int index, float brightness ) {
        const uint8_t* c = PALETTE[index % PALETTE_SIZE];
        return rgb( c[0] * brightness, c[1] * brightness, c[2] * brightness );
    }

    int cellIndex( int x, int y ) { return y * GRID + x; }

}


Territory::Territory() {

    srand( time(0) );
    this->_cells.assign( GRID * GRID, -1 );
    this->_trails.assign( GRID * GRID, -1 );

}

Territory::~Territory() {

    for ( Territory_Player* p: this->_players )
        delete p;

}

int Territory::_getPlayerIndex( Player* p ) {

    for ( int i = 0; i < this->_players.size(); ++i )
        if ( this->_players[i]->player->getID() == p->getID() )
            return i;

    return -1;

}

Territory_Player* Territory::_getPlayerById( int id ) {

    for ( Territory_Player* p: this->_players )
        if ( p->id == id )
            return p;

    return nullptr;

}

int Territory::_freeColor() {

    for ( int c = 0; c < PALETTE_SIZE; c++ ) {

        bool used = false;
        for ( Territory_Player* p: this->_players )
            if ( p->color == c ) used = true;
        if ( !used ) return c;

    }

    return this->_players.size() % PALETTE_SIZE;

}

void Territory::_clearPlayer( Territory_Player* p ) {

    for ( int i = 0; i < GRID * GRID; i++ ) {
        if ( this->_cells[i] == p->id ) this->_cells[i] = -1;
        if ( this->_trails[i] == p->id ) this->_trails[i] = -1;
    }
    p->trail.clear();

}

void Territory::_spawn( Territory_Player* p ) {

    int margin = SPAWN_RADIUS + 2;
    int x = GRID / 2, y = GRID / 2;

    // Look for a spot where the whole starting zone is free.
    for ( int attempt = 0; attempt < 200; attempt++ ) {

        x = margin + rand() % ( GRID - 2 * margin );
        y = margin + rand() % ( GRID - 2 * margin );

        bool free = true;
        for ( int dy = -SPAWN_RADIUS - 1; dy <= SPAWN_RADIUS + 1 && free; dy++ )
            for ( int dx = -SPAWN_RADIUS - 1; dx <= SPAWN_RADIUS + 1 && free; dx++ ) {
                int c = cellIndex( x + dx, y + dy );
                if ( this->_cells[c] != -1 || this->_trails[c] != -1 ) free = false;
            }
        for ( Territory_Player* o: this->_players )
            if ( o != p && o->alive && abs( o->x - x ) <= SPAWN_RADIUS + 1 && abs( o->y - y ) <= SPAWN_RADIUS + 1 )
                free = false;

        if ( free ) break;

    }

    for ( int dy = -SPAWN_RADIUS; dy <= SPAWN_RADIUS; dy++ )
        for ( int dx = -SPAWN_RADIUS; dx <= SPAWN_RADIUS; dx++ ) {
            int c = cellIndex( x + dx, y + dy );
            this->_cells[c] = p->id;
            this->_trails[c] = -1;
        }

    p->x = x;
    p->y = y;
    p->direction = rand() % 4;
    p->next_direction = p->direction;
    p->trail.clear();
    p->alive = true;
    p->respawn_timer = 0;

}

void Territory::_kill( Territory_Player* p ) {

    if ( !p->alive ) return;

    float cell = 1. / GRID;
    this->_explosions.push_back( { Vec2( ( p->x + 0.5 ) * cell, ( p->y + 0.5 ) * cell ), EXPLOSION_START_RADIUS } );

    _clearPlayer( p );
    p->alive = false;
    p->respawn_timer = RESPAWN_FRAMES;

}

void Territory::_capture( Territory_Player* p ) {

    for ( int c: p->trail ) {
        this->_cells[c] = p->id;
        this->_trails[c] = -1;
    }
    p->trail.clear();

    std::vector<bool> outside( GRID * GRID, false );
    std::queue<int> queue;

    for ( int i = 0; i < GRID; i++ ) {
        for ( int c: { cellIndex( i, 0 ), cellIndex( i, GRID - 1 ), cellIndex( 0, i ), cellIndex( GRID - 1, i ) } ) {
            if ( this->_cells[c] != p->id && !outside[c] ) {
                outside[c] = true;
                queue.push( c );
            }
        }
    }

    while ( !queue.empty() ) {

        int c = queue.front();
        queue.pop();
        int x = c % GRID, y = c / GRID;

        for ( int d = 0; d < 4; d++ ) {
            int nx = x + DX[d], ny = y + DY[d];
            if ( nx < 0 || ny < 0 || nx >= GRID || ny >= GRID ) continue;
            int n = cellIndex( nx, ny );
            if ( outside[n] || this->_cells[n] == p->id ) continue;
            outside[n] = true;
            queue.push( n );
        }

    }

    for ( int c = 0; c < GRID * GRID; c++ ) {
        if ( outside[c] || this->_cells[c] == p->id ) continue;
        this->_cells[c] = p->id;
        this->_trails[c] = -1;
    }

    for ( Territory_Player* o: this->_players ) {

        if ( o == p || !o->alive ) continue;
        bool has_cells = false;
        for ( int c = 0; c < GRID * GRID && !has_cells; c++ )
            if ( this->_cells[c] == o->id ) has_cells = true;
        if ( !has_cells ) _kill( o );

    }

    for ( Territory_Player* o: this->_players ) {

        std::vector<int> kept;
        for ( int c: o->trail )
            if ( this->_trails[c] == o->id ) kept.push_back( c );
        o->trail = kept;

    }

}

void Territory::_step() {

    for ( Territory_Player* p: this->_players ) {

        if ( !p->alive ) continue;
        p->direction = p->next_direction;
        int nx = p->x + DX[p->direction];
        int ny = p->y + DY[p->direction];

        if ( nx < 0 || ny < 0 || nx >= GRID || ny >= GRID ) {
            _kill( p );
            continue;
        }

        p->x = nx;
        p->y = ny;

    }

    for ( Territory_Player* a: this->_players )
        for ( Territory_Player* b: this->_players )
            if ( a != b && a->alive && b->alive && a->x == b->x && a->y == b->y ) {
                _kill( a );
                _kill( b );
            }

    for ( Territory_Player* p: this->_players ) {

        if ( !p->alive ) continue;
        int owner = this->_trails[cellIndex( p->x, p->y )];
        if ( owner == -1 ) continue;
        Territory_Player* victim = _getPlayerById( owner );
        if ( victim != nullptr ) _kill( victim );

    }

    for ( Territory_Player* p: this->_players ) {

        if ( !p->alive ) continue;
        int c = cellIndex( p->x, p->y );

        if ( this->_cells[c] == p->id ) {
            if ( !p->trail.empty() ) _capture( p );
        } else {
            this->_trails[c] = p->id;
            p->trail.push_back( c );
        }

    }

}

bool Territory::addPlayer( Player* p ) {

    std::lock_guard<std::mutex> lock( this->_mutex );

    Territory_Player* tmp = new Territory_Player();
    tmp->player = p;
    tmp->id = this->_next_id++;
    tmp->color = _freeColor();
    this->_players.push_back( tmp );
    _spawn( tmp );

    return true;

}

bool Territory::removePlayer( Player* p ) {

    std::lock_guard<std::mutex> lock( this->_mutex );

    int index = _getPlayerIndex( p );
    if ( index == -1 ) return false;

    _clearPlayer( this->_players[index] );
    delete this->_players[index];
    this->_players.erase( this->_players.begin() + index );

    return true;

}

bool Territory::updatePlayer( Player* p, std::vector<Value> v ) {

    if ( v.empty() || !v[0].number ) return false;
    bool pressed = v.size() < 2 || ( v[1].number && *v[1].number == 1 );
    int code = *v[0].number;
    if ( !pressed || code > 3 ) return true;

    std::lock_guard<std::mutex> lock( this->_mutex );

    int index = _getPlayerIndex( p );
    if ( index == -1 ) return false;

    Territory_Player* player = this->_players[index];
    // No U-turn into trail.
    if ( ( code + 2 ) % 4 != player->direction )
        player->next_direction = code;

    return true;

}

bool Territory::isRunning() { return true; }

bool Territory::render( Image* img ) {

    std::lock_guard<std::mutex> lock( this->_mutex );

    float cell = 1. / GRID;
    float size = cell + img->weigthUnit();

    for ( int y = 0; y < GRID; y++ ) {
        for ( int x = 0; x < GRID; x++ ) {

            int c = cellIndex( x, y );
            int owner = this->_cells[c];
            float brightness = 1.;
            if ( this->_trails[c] != -1 ) {
                owner = this->_trails[c];
                brightness = 0.45;
            }
            if ( owner == -1 ) continue;

            Territory_Player* p = _getPlayerById( owner );
            if ( p == nullptr ) continue;

            img->setDrawingColor( paletteColor( p->color, brightness ) );
            img->drawRect( x * cell, y * cell, size, size );

        }
    }

    for ( Territory_Player* p: this->_players ) {

        if ( !p->alive ) continue;
        float border = cell * 0.5;
        img->setDrawingColor( rgb( 255, 255, 255 ) );
        img->drawRect( p->x * cell - border, p->y * cell - border, cell + 2 * border, cell + 2 * border );
        img->setDrawingColor( paletteColor( p->color, 1. ) );
        img->drawRect( p->x * cell, p->y * cell, size, size );

    }

    for ( const Territory_Explosion& e: this->_explosions ) {

        img->setDrawingColor( rgb( 255, 255, 255 ) );
        img->drawCircle( e.position.x - e.radius, e.position.y - e.radius, e.radius );
        float inner = e.radius - EXPLOSION_THICKNESS;
        if ( inner > 0 ) {
            img->setDrawingColor( rgb( 0, 0, 0 ) );
            img->drawCircle( e.position.x - inner, e.position.y - inner, inner );
        }

    }

    return true;

}

bool Territory::update() {

    std::lock_guard<std::mutex> lock( this->_mutex );

    for ( int i = 0; i < this->_explosions.size(); i++ ) {

        this->_explosions[i].radius *= EXPLOSION_GROWTH;
        if ( this->_explosions[i].radius >= EXPLOSION_MAX_RADIUS ) {
            this->_explosions.erase( this->_explosions.begin() + i );
            i--;
        }

    }

    for ( Territory_Player* p: this->_players )
        if ( !p->alive && --p->respawn_timer <= 0 )
            _spawn( p );

    if ( ++this->_frame % STEP_FRAMES == 0 )
        _step();

    return true;

}

bool Territory::reset() {

    std::lock_guard<std::mutex> lock( this->_mutex );

    for ( Territory_Player* p: this->_players )
        delete p;
    this->_players.clear();
    this->_cells.assign( GRID * GRID, -1 );
    this->_trails.assign( GRID * GRID, -1 );
    this->_explosions.clear();
    this->_next_id = 0;
    this->_frame = 0;

    return true;

}

int Territory::getControllerType() {

    return 2;

}

std::string Territory::getName() {

    return "Territory";

}
