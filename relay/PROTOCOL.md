# Relay protocol

## Message flow
![Relay message flow](docs/relay_flow.png)

```mermaid
sequenceDiagram
    autonumber
    participant P as Phone (player)
    participant R as Relay server
    participant M as LED Matrix (Raspberry Pi)

    M->>R: connect to /matrix
    Note over R,M: the Pi opens the connection, so firewalls are no problem

    P->>R: connect
    Note over R: gives the player an ID, here 1
    R->>M: 1,CONNECT,0
    Note right of R: "player 1 arrived"
    M->>R: 1,PASS,0,Player 0
    Note left of M: "tell player 1 their name"
    R->>P: 0,Player 0

    P->>R: 1,0,1
    Note left of R: "vote for game 1 (SpaceAdventure)"
    R->>M: 1,PASS,1,0,1
    Note right of R: same message + label "from player 1"

    M->>R: ALL,PASS,3,0,1
    Note left of M: "tell everybody: votes are Pong 0, SpaceAdventure 1"
    R->>P: 3,0,1

    P-xR: closes the tab
    R->>M: 1,DISCONNECT,0
    Note right of R: "player 1 left"
```

## Messages

| Direction | Message | Meaning |
|-----------|---------|---------|
| Relay to Pi | `ID,CONNECT,0` | player ID connected |
| Relay to Pi | `ID,PASS,text` | player ID sent `text` |
| Relay to Pi | `ID,DISCONNECT,0` | player ID left |
| Pi to relay | `ID,PASS,text` | send `text` to player ID |
| Pi to relay | `ALL,PASS,text` | send `text` to every player |

## Connection close codes

| Code | Reason | Meaning |
|------|--------|---------|
| 1013 | LED matrix is offline | no Pi connected (or it went away): a phone is refused or dropped and should retry |
| 1013 | LED matrix reconnected | a new Pi took over: players must register again |
| 4000 | replaced by a newer connection | sent to the old Pi when a new Pi connects |
| 4001 | bad token | the `/matrix` connection did not send the right `X-Relay-Token` header |
