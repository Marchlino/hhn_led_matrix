# WebSocket Relay Server (middleman)

The relay lets players connect to the LED Matrix from outside its local network.
The Raspberry Pi opens one outgoing WebSocket connection to the relay.
Players connect to the relay instead of the Pi, and the relay forwards their
messages through that single connection.

Phone  <--WebSocket-->  Relay server  <--one WebSocket-->  Raspberry Pi (LED Matrix)

## Run

```bash
pip install -r requirements.txt
export RELAY_TOKEN="choose-a-long-secret"
python server.py
```

The server listens on port 8765 on all interfaces.
If `RELAY_TOKEN` is not set, anyone can connect as the LED Matrix and the server prints a warning (development only).

## Bridge (runs on the Raspberry Pi)

The C++ game does not connect to the relay itself. `bridge.py` does it for the game:
it opens one connection to the relay (`/matrix`) and, for every player the relay announces,
one normal local WebSocket to the game (`/ws`), like a phone on the local network.

```bash
export RELAY_TOKEN="the-same-secret-as-on-the-relay"
python bridge.py --relay ws://RELAY:8765/matrix --game ws://localhost:8000/ws
```

If the relay connection drops, the bridge tries again every 3 seconds. If the relay answers 4000 (another Pi took over) or 4001 (wrong token), it stops.

## Test

`test_bridge.py` runs the whole chain in one process (fake phones, relay, bridge, fake game) and prints PASS or FAIL for each step:

```bash
python test_bridge.py
```

`test_relay.py` starts a fake Pi and N fake phones, lets every phone vote, and prints how many connected, how many got an answer and a broadcast, and the round trip time.

```bash
python server.py                                   # terminal 1
python test_relay.py --phones 20 --token "choose-a-long-secret"   # terminal 2
```

Measured on one computer (relay, fake Pi and phones together, so no internet delay):

| Phones | All connected, answered and got the broadcast | Round trip avg |
|--------|-----------------------------------------------|----------------|
| 5 | yes | about 3.5 ms |
| 20 | yes | about 7 ms |
| 50 | yes | about 12.5 ms |

## Connections

| Who | Connects to | Meaning |
|-----|-------------|---------|
| LED Matrix (Pi) | `ws://RELAY:8765/matrix` | upstream connection, only one at a time. Must send the header `X-Relay-Token: <RELAY_TOKEN>` |
| Player (phone) | `ws://RELAY:8765/<any other path>` | one connection per player, no token needed |

(`RELAY` is the address of the machine that runs the relay.)

## Messages

Relay to Pi:

| Message | Meaning |
|---------|---------|
| `ID,CONNECT,0` | player ID connected |
| `ID,PASS,text` | player ID sent text |
| `ID,DISCONNECT,0` | player ID left |

Pi to relay:

| Message | Meaning |
|---------|---------|
| `ID,PASS,text` | send text to player ID |
| `ALL,PASS,text` | send text to every player |

The text is the normal game protocol (for example `1,0,1` for a vote).

## Special cases

| Situation | What the relay does |
|-----------|---------------------|
| A player connects while no Pi is connected | closes the player's connection with code 1013 "LED matrix is offline" (the web client retries) |
| A second Pi connects | the newest connection wins: the old Pi is closed with code 4000 "replaced by a newer connection", and all players are closed with 1013 so they register again with the new Pi |
| The Pi disconnects | all players are closed with 1013 "LED matrix went offline" |
| A `/matrix` connection has a missing or wrong token | closed with code 4001 "bad token" |
| A message goes to a connection that is already closed | ignored, it does not crash the relay |

## Status

- [x] Relay server (basic)
- [x] Refuses players while the Pi is offline
- [x] Does not crash on closed connections
- [x] Newest Pi connection wins
- [x] Token for the Pi connection
- [x] Logging
- [x] Pi side: `bridge.py` (tested with a fake game, not yet with the real game on the Pi)
- [ ] Relay mode in the C++ program (Network)
- [ ] TLS (`wss://`)
- [ ] Serving the web page

See [PROTOCOL.md](PROTOCOL.md) for the message flow.
