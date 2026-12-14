#include <cstdlib>
#include <ctime>

#include "SpaceAdventure.hpp"
#include "../network/Player.hpp"
#include "logger.h"


namespace {

    const float ASTEROID_RADIUS = 0.03;
    const float SPACESHIP_RADIUS = 0.05;
    const float BULLET_RADIUS = 0.01;
    const float BULLET_SPEED = 0.02;
    const float ASTEROID_SPEED = 0.01;
    const float HIT_ROTATION = 45.;
    const float ROTATION_EASING = 0.1;
    const Vec3 SPACESHIP_BASE_ROTATION = Vec3(90, 180, 90);
    const float EXPLOSION_START_RADIUS = 0.005;
    const float EXPLOSION_MAX_RADIUS = 0.08;
    const float EXPLOSION_GROWTH = 1.2;
    const float EXPLOSION_THICKNESS = 0.01;

    float randomRange( float min, float max ) {
        return min + ( max - min ) * ( rand() / (float)RAND_MAX );
    }

}

SpaceAdventure::SpaceAdventure() {

    this->_asteroids_mesh = new Object3D_Mesh( "assets/SpaceAdventure/asteroid.obj" );
    this->_player_mesh = new Object3D_Mesh( "assets/SpaceAdventure/spaceship.obj" );

    srand( time(0) );

    for ( int i = 0; i < 10; i++ ) {

        this->_asteroids.push_back( new SpaceAdventure_Asteroid() );
        this->_asteroids.back()->obj = Object3D( this->_asteroids_mesh );
        this->_asteroids.back()->obj.position = Vec3(0, 0, 20);
        this->_respawnAsteroid( this->_asteroids.back() );

    }

    this->_camera = new Camera();

}

SpaceAdventure::~SpaceAdventure() {

    for ( SpaceAdventure_Asteroid* obj: this->_asteroids )
        delete obj;
    for ( SpaceAdventure_Player* p: this->_players )
        delete p;
    delete this->_asteroids_mesh;
    delete this->_player_mesh;
    delete this->_camera;

}

void SpaceAdventure::_respawnAsteroid( SpaceAdventure_Asteroid* a ) {

    // Spawn above the screen, staggered so asteroids don't arrive all at once.
    a->position.x = randomRange( 0.05, 0.95 );
    a->position.y = randomRange( -1.0, -ASTEROID_RADIUS );

}

int SpaceAdventure::_getPlayerIndex(Player* p) {

    for (int i = 0; i < this->_players.size(); ++i) {

        if (this->_players[i]->player->getID() == p->getID()) {

            return i;

        }

    }

    return -1;

}

bool SpaceAdventure::addPlayer(Player* p ) {

    std::lock_guard<std::mutex> lock( this->_mutex );
    SpaceAdventure_Player* tmp = new SpaceAdventure_Player();
    tmp->spaceship = Object3D( this->_player_mesh );
    tmp->spaceship.position = Vec3(0, 0, 20);
    tmp->rotation = SPACESHIP_BASE_ROTATION;
    tmp->player = p;
    tmp->position = Vec2(0.5, 0.8);
    tmp->direction = Vec2(0, 0);
    tmp->shoot = false;

    this->_players.push_back(tmp);

    return true;

}

bool SpaceAdventure::removePlayer(Player* p) {

    std::lock_guard<std::mutex> lock( this->_mutex );
    int index = _getPlayerIndex(p);
    if ( index == -1 ) return false;
    delete this->_players[index];
    this->_players.erase( this->_players.begin() + index );

    return true;

}
bool SpaceAdventure::updatePlayer(Player* p, std::vector<Value> v) {

    if ( v.empty() || !v[0].number ) return false;
    bool pressed = v.size() < 2 || ( v[1].number && *v[1].number == 1 );

    std::lock_guard<std::mutex> lock( this->_mutex );
    int index = _getPlayerIndex(p);
    if ( index == -1 ) return false;
    switch (v[0].number.value()) {

        case 0: this->_players[index]->direction.y -= 0.01; break;
        case 1: this->_players[index]->direction.x += 0.01; break;
        case 2: this->_players[index]->direction.y += 0.01; break;
        case 3: this->_players[index]->direction.x -= 0.01; break;
        case 4: if ( pressed ) this->_players[index]->shoot = true; break;

    }

    return true;

}
bool SpaceAdventure::isRunning() { return true; }

bool SpaceAdventure::render(Image *i) {

    std::lock_guard<std::mutex> lock( this->_mutex );

    if ( this->_iterations == 0 ) {
        initCamera( i, this->_camera, 60 );
    }
    this->_iterations++;

    for ( const SpaceAdventure_Explosion& e: this->_explosions ) {

        i->setDrawingColor(rgb(255, 255, 255));
        i->drawCircle(e.position.x - e.radius, e.position.y - e.radius, e.radius);
        float inner = e.radius - EXPLOSION_THICKNESS;
        if ( inner > 0 ) {
            i->setDrawingColor(rgb(0, 0, 0));
            i->drawCircle(e.position.x - inner, e.position.y - inner, inner);
        }

    }

    for ( SpaceAdventure_Asteroid* obj: this->_asteroids ) {

        for (const Object3D_Tri& t : obj->obj.tris) {
            i->setDrawingColor(rgb(t.r, t.g, t.b8));
            i->drawTriangle(t.a.x + obj->position.x, t.a.y + obj->position.y, t.b.x + obj->position.x, t.b.y + obj->position.y, t.c.x + obj->position.x, t.c.y + obj->position.y);
        }

    }
    for ( SpaceAdventure_Player* p: this->_players ) {

        for (const Object3D_Tri& t : p->spaceship.tris) {
            i->setDrawingColor(rgb(t.r, t.g, t.b8));
            i->drawTriangle(t.a.x + p->position.x, t.a.y + p->position.y, t.b.x + p->position.x, t.b.y + p->position.y, t.c.x + p->position.x, t.c.y + p->position.y);
        }

    }
    i->setDrawingColor(rgb(255, 230, 40));
    for ( Vec2 v: this->_bullets )
        i->drawCircle(v.x - BULLET_RADIUS, v.y - BULLET_RADIUS, BULLET_RADIUS);

    std::string score = std::to_string( this->_global_score );
    float width = 0.05 * score.size();
    i->setDrawingColor(rgb(255, 255, 255));
    i->drawText( score, 0.5 - width / 2, 0.01, width, 0.08 );

    return true;

}

bool SpaceAdventure::update() {

    std::lock_guard<std::mutex> lock( this->_mutex );

    for ( SpaceAdventure_Asteroid* obj: this->_asteroids ) {

        obj->position.y += ASTEROID_SPEED;
        obj->rotation.z += 1.;
        obj->rotation.x += 2.;
        obj->rotation.y += 4.;
        obj->obj.rotation = obj->rotation;
        if ( obj->position.y > 1. + ASTEROID_RADIUS )
            this->_respawnAsteroid( obj );
        obj->obj.calculateTriangles( this->_camera );

    }

    for ( SpaceAdventure_Player* p: this->_players ) {

        if ( p->shoot ) {
            this->_bullets.push_back( Vec2(p->position.x, p->position.y - SPACESHIP_RADIUS) );
            p->shoot = false;
        }
        p->position += p->direction;
        p->direction *= 0.9;
        if ( p->position.y > 0.9 )
            p->position.y = 0.9;
        else if ( p->position.y < 0.1 )
            p->position.y = 0.1;
        if ( p->position.x > 0.9 )
            p->position.x = 0.9;
        else if ( p->position.x < 0.1 )
            p->position.x = 0.1;
        // Hits push the rotation away from its resting pose; ease it back.
        p->rotation += ( SPACESHIP_BASE_ROTATION - p->rotation ) * ROTATION_EASING;
        p->spaceship.rotation = Vec3(
            p->rotation.x + (p->direction.x * 1800),
            p->rotation.y + (p->direction.y * 900),
            p->rotation.z
        );
        p->spaceship.calculateTriangles( this->_camera );

    }

    for ( int i = 0; i < this->_bullets.size(); i++ ) {

        this->_bullets[i].y -= BULLET_SPEED;
        bool remove = this->_bullets[i].y < 0;

        for ( SpaceAdventure_Asteroid* obj: this->_asteroids ) {

            if ( remove ) break;
            if ( distance( this->_bullets[i], obj->position ) < ASTEROID_RADIUS + BULLET_RADIUS ) {
                this->_global_score++;
                this->_explosions.push_back( { obj->position, EXPLOSION_START_RADIUS } );
                this->_respawnAsteroid( obj );
                remove = true;
            }

        }

        if ( remove ) {
            this->_bullets.erase( this->_bullets.begin() + i );
            i--;
        }

    }

    for ( SpaceAdventure_Player* p: this->_players ) {

        for ( SpaceAdventure_Asteroid* obj: this->_asteroids ) {

            if ( distance( p->position, obj->position ) < ASTEROID_RADIUS + SPACESHIP_RADIUS ) {
                this->_global_score--;
                p->rotation.y += HIT_ROTATION;
                this->_respawnAsteroid( obj );
            }

        }

    }

    for ( int i = 0; i < this->_explosions.size(); i++ ) {

        this->_explosions[i].radius *= EXPLOSION_GROWTH;
        if ( this->_explosions[i].radius >= EXPLOSION_MAX_RADIUS ) {
            this->_explosions.erase( this->_explosions.begin() + i );
            i--;
        }

    }

    return true;

}

bool SpaceAdventure::reset() {

    std::lock_guard<std::mutex> lock( this->_mutex );
    for ( SpaceAdventure_Asteroid* s: this->_asteroids )
        this->_respawnAsteroid( s );
    for ( SpaceAdventure_Player* p: this->_players )
        delete p;
    this->_players.clear();
    this->_bullets.clear();
    this->_explosions.clear();
    this->_global_score = 0;

    return true;

}

int SpaceAdventure::getControllerType() {

    return 2;

}

std::string SpaceAdventure::getName() {

    return "Space Adventure";

}
