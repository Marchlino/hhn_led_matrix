import asyncio
import hmac
import logging
import os
import websockets

logging.basicConfig(level=logging.INFO, format="%(asctime)s %(levelname)s %(message)s")
log = logging.getLogger("relay")

# Secret that the Pi must send to use /matrix. Set it before starting:
#   export RELAY_TOKEN="choose-a-long-secret"
RELAY_TOKEN = os.environ.get("RELAY_TOKEN", "")

# Keep track of the connections
matrix_connection = None
players = {}
next_player_id = 1

async def safe_send(ws, message):
    """Send a message. If the socket is already closed, ignore it instead of crashing."""
    try:
        await ws.send(message)
        return True
    except websockets.exceptions.ConnectionClosed:
        return False

def token_ok(websocket):
    """True if the connection may act as the LED matrix."""
    if not RELAY_TOKEN:
        return True  # no token configured: open (development only)
    request = getattr(websocket, "request", None)
    given = request.headers.get("X-Relay-Token", "") if request else ""
    return hmac.compare_digest(given, RELAY_TOKEN)

async def drop_all_players(reason):
    """Close every player connection, so their phones reconnect and register again."""
    for p_ws in list(players.values()):
        await p_ws.close(code=1013, reason=reason)

async def handle_matrix(websocket):
    """Handles the single connection from the LED Matrix."""
    global matrix_connection

    # The newest Pi connection wins: close the old one first
    old = matrix_connection
    if old is not None:
        matrix_connection = None
        log.info("A new LED Matrix connected, replacing the old connection.")
        await old.close(code=4000, reason="replaced by a newer connection")
        # The new Pi does not know the old players, so they must register again
        await drop_all_players("LED matrix reconnected")

    matrix_connection = websocket
    log.info("LED Matrix connected to the Middleman!")
    
    try:
        async for message in websocket:
            # Matrix sends messages like "1,PASS,5" (PlayerID, Relay Command, Request)
            if "," in message:
                parts = message.split(",", 2)
                if len(parts) == 3:
                    target_id, command, payload = parts
                    
                    # Only forward PASS commands to players
                    if command == "PASS":
                        if target_id.upper() == "ALL":
                            # Broadcast to everyone
                            for p_ws in list(players.values()):
                                await safe_send(p_ws, payload)
                        elif target_id.isdigit() and int(target_id) in players:
                            # Send to a specific player
                            await safe_send(players[int(target_id)], payload)
    except websockets.exceptions.ConnectionClosed:
        pass  # a connection that closes with a special code is normal, not an error
    finally:
        # Only clear it if this is still the current Pi (an old one may close late)
        if matrix_connection is websocket:
            matrix_connection = None
            await drop_all_players("LED matrix went offline")
        log.info("LED Matrix disconnected.")

async def handle_player(websocket):
    """Handles connections from individual players' phones."""
    global next_player_id

    # No Pi connected: refuse the player right away
    if matrix_connection is None:
        await websocket.close(code=1013, reason="LED matrix is offline")
        return

    my_id = next_player_id
    next_player_id += 1
    
    players[my_id] = websocket
    log.info(f"Player {my_id} connected!")

    try:
        # Notify matrix of a new connection
        if matrix_connection:
            await safe_send(matrix_connection, f"{my_id},CONNECT,0")

        async for message in websocket:
            # Forward player requests using the PASS command
            if matrix_connection:
                await safe_send(matrix_connection, f"{my_id},PASS,{message}")
    except websockets.exceptions.ConnectionClosed:
        pass  # a phone that drops its connection is normal, not an error
    finally:
        # Clean up when they leave
        players.pop(my_id, None)
        # Notify matrix of disconnection
        if matrix_connection:
            await safe_send(matrix_connection, f"{my_id},DISCONNECT,0")
        log.info(f"Player {my_id} disconnected.")

async def middleman(websocket):
    """Routes the connection to the right place."""
    path = getattr(websocket, "request", None)
    route = path.path if path else getattr(websocket, "path", "/")
    route = route.split("?")[0]
    
    if route == "/matrix":
        if not token_ok(websocket):
            log.warning("Rejected a /matrix connection: wrong or missing token")
            await websocket.close(code=4001, reason="bad token")
            return
        await handle_matrix(websocket)
    else:
        await handle_player(websocket)

async def start_server():
    if not RELAY_TOKEN:
        log.warning("RELAY_TOKEN is not set: anyone can connect as the LED matrix!")
    log.info("Middleman Server starting on port 8765...")
    async with websockets.serve(middleman, "0.0.0.0", 8765):
        await asyncio.Future()  # run forever

if __name__ == "__main__":
    asyncio.run(start_server())
