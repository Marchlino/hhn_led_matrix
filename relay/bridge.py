"""Bridge: connects the relay to the game on the Raspberry Pi.

The C++ game only speaks to phones that connect to its own web server (/ws).
The relay only speaks to ONE connection (/matrix). This script sits in between:

    relay  <--one connection-->  bridge.py  <--one connection per player-->  game (/ws)

For every player that the relay announces (ID,CONNECT,0) the bridge opens a
normal local WebSocket to the game, exactly like a phone on the local network
would. Messages are then copied in both directions:

    relay -> game:   ID,PASS,text   =>  text is sent on the connection of player ID
    game  -> relay:  text from the connection of player ID  =>  ID,PASS,text
    relay -> game:   ID,DISCONNECT,0 => the local connection of player ID is closed

Run it on the Pi (the game must be running):

    export RELAY_TOKEN="the-same-secret-as-on-the-relay"
    python bridge.py --relay ws://RELAY:8765/matrix --game ws://localhost:8000/ws
"""
import argparse
import asyncio
import logging
import os

import websockets

log = logging.getLogger("bridge")


async def run_bridge(relay_url, game_url, token):
    """One session: connect to the relay and forward until the connection ends."""
    headers = {"X-Relay-Token": token} if token else {}
    local = {}   # player ID -> connection to the local game
    tasks = {}   # player ID -> task that copies game -> relay

    async with websockets.connect(relay_url, additional_headers=headers) as relay:
        log.info("Connected to the relay %s", relay_url)

        async def game_to_relay(player_id, game_ws):
            try:
                async for text in game_ws:
                    await relay.send(f"{player_id},PASS,{text}")
            except websockets.exceptions.ConnectionClosed:
                pass

        try:
            async for message in relay:
                try:
                    player_id, command, payload = message.split(",", 2)
                except ValueError:
                    log.warning("Ignoring a message in the wrong format: %r", message)
                    continue

                if command == "CONNECT":
                    game_ws = await websockets.connect(game_url)
                    local[player_id] = game_ws
                    tasks[player_id] = asyncio.create_task(game_to_relay(player_id, game_ws))
                    log.info("Player %s connected", player_id)
                elif command == "PASS" and player_id in local:
                    try:
                        await local[player_id].send(payload)
                    except websockets.exceptions.ConnectionClosed:
                        log.warning("The game closed the connection of player %s", player_id)
                elif command == "DISCONNECT" and player_id in local:
                    await local.pop(player_id).close()
                    tasks.pop(player_id).cancel()
                    log.info("Player %s left", player_id)
        finally:
            for task in tasks.values():
                task.cancel()
            for game_ws in local.values():
                await game_ws.close()


async def main():
    parser = argparse.ArgumentParser(description="Connect the game to the relay")
    parser.add_argument("--relay", required=True, help="e.g. ws://relay.example.com:8765/matrix")
    parser.add_argument("--game", default="ws://localhost:8000/ws", help="the game's WebSocket")
    parser.add_argument("--token", default=os.environ.get("RELAY_TOKEN", ""))
    args = parser.parse_args()
    logging.basicConfig(level=logging.INFO, format="%(asctime)s %(levelname)s %(message)s")

    while True:
        try:
            await run_bridge(args.relay, args.game, args.token)
            log.info("The relay closed the connection")
        except websockets.exceptions.ConnectionClosed as e:
            code = e.rcvd.code if e.rcvd else None
            if code in (4000, 4001):
                log.error("The relay does not accept this bridge: %s %s", code, e.rcvd.reason)
                return  # replaced by another Pi, or wrong token: do not retry
            log.warning("Connection to the relay lost (%s)", code)
        except (OSError, websockets.exceptions.WebSocketException) as e:
            log.warning("Cannot reach the relay or the game: %s", e)
        log.info("Trying again in 3 seconds")
        await asyncio.sleep(3)


if __name__ == "__main__":
    asyncio.run(main())
