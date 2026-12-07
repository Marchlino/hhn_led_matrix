# WebSocket Relay Server (middleman)

The relay lets players connect to the LED Matrix from outside its local network.
The Raspberry Pi opens one outgoing WebSocket connection to the relay.
Players connect to the relay instead of the Pi, and the relay forwards their
messages through that single connection.

Phone  <--WebSocket-->  Relay server  <--one WebSocket-->  Raspberry Pi (LED Matrix)

## Run

pip install -r requirements.txt
python server.py

The server listens on port 8765 on all interfaces.

## Connections

| Who | Connects to | Meaning |
|-----|-------------|---------|
| LED Matrix (Pi) | ws://<relay>:8765/matrix | upstream connection, only one is expected |
| Player (phone) | ws://<relay>:8765/<any other path> | one connection per player |

## Messages

Relay to Pi:

| Message | Meaning |
|---------|---------|
| ID,CONNECT,0 | player ID connected |
| ID,PASS,text | player ID sent text |
| ID,DISCONNECT,0 | player ID left |

Pi to relay:

| Message | Meaning |
|---------|---------|
| ID,PASS,text | send text to player ID |
| ALL,PASS,text | send text to every player |

The text is the normal game protocol (for example 1,0,2 for a vote).

## Status

- [x] Relay server (basic)
- [ ] Relay mode in the C++ program (Network)
- [ ] Authentication and TLS
- [ ] Serving the web page
See [PROTOCOL.md](PROTOCOL.md) for the message flow.
