# Architecture diagrams

### System overview
![4.1 System overview](diagrams/09_overview.png)

The devices (phones, router, Raspberry Pi, JoyIt board, LED panels) and how they communicate.

### Layers of the display system
![4.2 Layers of the display system](diagrams/08_layers.png)

How one frame travels from the game, through the Image and the driver, to the LEDs.

### Module diagram
![4.3 Module diagram](diagrams/05_modules.png)

The parts of the C++ program and which part uses which.

### Sequence: player connects, makes a request and leaves
![4.4 Sequence: player connects, makes a request and leaves](diagrams/01_connect_request_leave.png)

What happens when a player connects, votes or plays, and leaves.

### Sequence: server sends updates to the players
![4.5 Sequence: server sends updates to the players](diagrams/02_server_sends_update.png)

How the server tells all phones that something changed.

### Sequence: internal update process
![4.6 Sequence: internal update process](diagrams/03_internal_update.png)

What the main loop does in every frame: count votes, switch game, update.

### Sequence: rendering
![4.7 Sequence: rendering](diagrams/04_rendering.png)

How a frame is drawn into the Image and shown by the display driver.

### Class diagram: front end
![4.8 Class diagram: front end](diagrams/06_class_frontend.png)

The parts of the web client (game.js) and the messages it sends.

### Class diagram: back end
![4.9 Class diagram: back end](diagrams/07_class_backend.png)

All C++ classes with their main fields, methods and relationships.
