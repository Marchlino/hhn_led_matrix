"""Test and load test for the relay.

It starts a fake Pi and N fake phones, lets every phone vote, and measures:
  1. round trip: phone sends a vote -> phone gets the vote counts back
  2. broadcast:  the Pi sends one message to ALL -> every phone must receive it

Usage:
    python server.py                       (in another terminal)
    python test_relay.py                   (5 phones)
    python test_relay.py --phones 20
    python test_relay.py --phones 20 --token "choose-a-long-secret"
"""
import argparse
import asyncio
import time

import websockets


async def fake_pi(url, token, votes, ready):
    """Pretends to be the LED matrix: counts votes and answers like the game does."""
    headers = {"X-Relay-Token": token} if token else {}
    async with websockets.connect(url + "/matrix", additional_headers=headers) as pi:
        ready.set()
        try:
            async for message in pi:
                player_id, command, payload = message.split(",", 2)
                if command == "PASS" and payload.startswith("1,0,"):
                    game = int(payload.split(",")[2])        # "1,0,<game>" = vote
                    votes[game] += 1
                    # "3,<votes game 0>,<votes game 1>" = vote counts, sent to this player
                    await pi.send(f"{player_id},PASS,3,{votes[0]},{votes[1]}")
                elif command == "PASS" and payload == "broadcast-test":
                    await pi.send("ALL,PASS,3,broadcast")
        except websockets.exceptions.ConnectionClosed as e:
            print(f"fake Pi: connection closed by the relay: {e.rcvd.code} {e.rcvd.reason}")


async def fake_phone(number, url, results):
    """Pretends to be one phone: connects, votes, measures the answer time."""
    try:
        phone = await websockets.connect(url)
        await asyncio.sleep(0.2)                          # a refused phone is closed right away
        await phone.ping()
    except websockets.exceptions.ConnectionClosed as e:
        results["refused"] += 1
        results["refused_reason"] = f"{e.rcvd.code} {e.rcvd.reason}"
        return
    async with phone:
        results["connected"] += 1
        await asyncio.sleep(0.5)                          # let everybody connect
        start = time.perf_counter()
        await phone.send(f"1,0,{number % 2}")             # vote for game 0 or 1
        reply = await asyncio.wait_for(phone.recv(), 5)
        results["round_trip_ms"].append((time.perf_counter() - start) * 1000)
        assert reply.startswith("3,"), reply
        results["got_reply"] += 1
        # wait for the broadcast the test sends later
        message = await asyncio.wait_for(phone.recv(), 10)
        if message == "3,broadcast":
            results["got_broadcast"] += 1


async def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--url", default="ws://localhost:8765")
    parser.add_argument("--phones", type=int, default=5)
    parser.add_argument("--token", default="")
    args = parser.parse_args()

    votes = [0, 0]
    ready = asyncio.Event()
    results = {"connected": 0, "refused": 0, "got_reply": 0, "got_broadcast": 0, "round_trip_ms": []}

    pi_task = asyncio.create_task(fake_pi(args.url, args.token, votes, ready))
    await asyncio.wait_for(ready.wait(), 5)

    phones = [asyncio.create_task(fake_phone(i, args.url, results)) for i in range(args.phones)]
    await asyncio.sleep(2)                                # all phones have voted by now

    # the Pi asks the relay to broadcast: a player sends a special message the fake Pi recognizes
    try:
        async with websockets.connect(args.url) as trigger:
            await trigger.send("broadcast-test")
            await asyncio.gather(*phones, return_exceptions=True)
    except websockets.exceptions.ConnectionClosed:
        print("could not send the broadcast trigger: the relay refused the connection")
        await asyncio.gather(*phones, return_exceptions=True)

    times = results["round_trip_ms"]
    if results["refused"]:
        print(f"phones refused:     {results['refused']} ({results.get('refused_reason')})")
    print(f"phones connected:   {results['connected']} / {args.phones}")
    print(f"got vote reply:     {results['got_reply']} / {args.phones}")
    print(f"got broadcast:      {results['got_broadcast']} / {args.phones}")
    if times:
        print(f"round trip (ms):    min {min(times):.1f}   avg {sum(times)/len(times):.1f}   max {max(times):.1f}")
    print(f"votes counted by Pi: game 0 = {votes[0]}, game 1 = {votes[1]}")
    ok = results["connected"] == results["got_reply"] == args.phones
    print("RESULT:", "OK" if ok else "FAILED")
    pi_task.cancel()


asyncio.run(main())
