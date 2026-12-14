"""Test of the whole chain, all in one process, no hardware needed:

    fake phones  ->  relay (server.py)  ->  bridge.py  ->  fake game

The fake game behaves like the real one in the parts that matter: it sends
"0,Player N" when a player connects and answers a vote "1,0,G" with "3,votes0,votes1".

Usage:   python test_bridge.py
"""
import asyncio
import importlib.util
import os
import sys

import websockets

os.environ["RELAY_TOKEN"] = "test-secret"
here = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, here)


def load(name):
    spec = importlib.util.spec_from_file_location(name, os.path.join(here, name + ".py"))
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


relay = load("server")
bridge = load("bridge")

RELAY_PORT, GAME_PORT = 8802, 8801
game = {"players": 0, "open": 0, "votes": [0, 0]}


async def fake_game(ws):
    game["players"] += 1
    game["open"] += 1
    await ws.send(f"0,Player {game['players']}")
    try:
        async for message in ws:
            if message.startswith("1,0,"):
                game["votes"][int(message.split(",")[2])] += 1
                await ws.send(f"3,{game['votes'][0]},{game['votes'][1]}")
    except websockets.exceptions.ConnectionClosed:
        pass
    finally:
        game["open"] -= 1


async def main():
    checks = []

    def check(text, ok):
        checks.append(ok)
        print(("PASS  " if ok else "FAIL  ") + text)

    async with websockets.serve(relay.middleman, "localhost", RELAY_PORT), \
               websockets.serve(fake_game, "localhost", GAME_PORT):
        bridge_task = asyncio.create_task(bridge.run_bridge(
            f"ws://localhost:{RELAY_PORT}/matrix", f"ws://localhost:{GAME_PORT}/ws", "test-secret"))
        await asyncio.sleep(0.5)

        phones = [await websockets.connect(f"ws://localhost:{RELAY_PORT}") for _ in range(3)]
        names = [await asyncio.wait_for(p.recv(), 2) for p in phones]
        check(f"3 phones connect through the relay and the game greets them: {names}",
              names == ["0,Player 1", "0,Player 2", "0,Player 3"])
        check("the game sees 3 connections", game["open"] == 3)

        for i, p in enumerate(phones):
            await p.send(f"1,0,{i % 2}")
        replies = [await asyncio.wait_for(p.recv(), 2) for p in phones]
        check(f"every phone gets its vote answer back: {replies}", all(r.startswith("3,") for r in replies))
        check(f"the game counted the votes: {game['votes']}", game["votes"] == [2, 1])

        await phones[0].close()
        await asyncio.sleep(0.5)
        check("a phone leaves: the game sees the connection close", game["open"] == 2)

        bridge_task.cancel()                      # the Pi side disappears
        await asyncio.sleep(0.5)
        closed = []
        for p in phones[1:]:
            try:
                await asyncio.wait_for(p.recv(), 2)
            except websockets.exceptions.ConnectionClosed as e:
                closed.append(e.rcvd.code)
        check(f"the Pi side goes away: the other phones are closed with {closed}", closed == [1013, 1013])
        check("the game connections are cleaned up", game["open"] == 0)

    print("RESULT:", "OK" if all(checks) else "FAILED")


asyncio.run(main())
