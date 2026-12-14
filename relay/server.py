import asyncio
import websockets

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

async def handle_matrix(websocket):
    """Handles the single connection from the LED Matrix."""
    global matrix_connection
    matrix_connection = websocket
    print("LED Matrix connected to the Middleman!")
    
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
    finally:
        matrix_connection = None
        print("LED Matrix disconnected.")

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
    print(f"Player {my_id} connected!")

    try:
        # Notify matrix of a new connection
        if matrix_connection:
            await safe_send(matrix_connection, f"{my_id},CONNECT,0")

        async for message in websocket:
            # Forward player requests using the PASS command
            if matrix_connection:
                await safe_send(matrix_connection, f"{my_id},PASS,{message}")
    finally:
        # Clean up when they leave
        players.pop(my_id, None)
        # Notify matrix of disconnection
        if matrix_connection:
            await safe_send(matrix_connection, f"{my_id},DISCONNECT,0")
        print(f"Player {my_id} disconnected.")

async def middleman(websocket):
    """Routes the connection to the right place."""
    path = getattr(websocket, "request", None)
    route = path.path if path else getattr(websocket, "path", "/")
    
    if route == "/matrix":
        await handle_matrix(websocket)
    else:
        await handle_player(websocket)

async def start_server():
    print("Middleman Server starting on port 8765...")
    async with websockets.serve(middleman, "0.0.0.0", 8765):
        await asyncio.Future()  # run forever

if __name__ == "__main__":
    asyncio.run(start_server())
