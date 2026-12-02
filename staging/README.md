# Panel Diagnostic Test Suite

This folder contains tools to verify LED panel connections and orientation for the HUB75 display system.

## Hardware Configuration

Driven directly through pigpio (no `simple_hub75`). Each board plug drives one serial chain.

| Group (plug) | Panels | Chain width | Scan | Notes |
|--------------|--------|-------------|------|-------|
| 1 | 4× 32×64, rotated to 64 high | 256 columns | 1/16 | E unused, rows repeat for addresses 16–31 |
| 2 | 2× 64×64 in series | 128 columns | 1/32 | Needs E on connector pin 8 |
| 3 | none | 0 | – | Unused |

Pins (BCM): address A–E = 22, 23, 24, 25, 15 · CLK = 17 · LAT = 4 · OE = 18.

## Panel Test Program

### Building (on the Pi)
```bash
g++ -std=c++17 -O2 -o panel_test staging/panel_test.cpp -lpigpio -lrt -lpthread
```

### Running
```bash
sudo ./panel_test [all|groups|colors|rows|panels|columns|checker]
```
`all` (default) runs every mode in order.

### Modes
- **groups**: each group/half in its own colour, 2 s each. Shows which R/G/B pair drives which half.
- **colors**: every lane shows red, green, then blue.
- **rows**: scan addresses 0–31, half 0 red and half 1 blue, 0.5 s each. Shows which rows each address lights.
- **panels**: one 64-column panel at a time, in chain order. Shows the physical order of panels in each chain.
- **columns**: every 8th column white, first column red, last column green. Shows column order and chain length.
- **checker**: white checkerboard on every lane. Shows pixel addressing and panel boundaries.

## Interpreting Results

Record what each mode shows, then compare it with the physical layout:

- **groups**: the bottom and top chains should each light on half 0 and half 1 with the colours from the groups mode. Group 3 should stay dark.
- **rows**: the top chain should show 32 distinct rows per half. The bottom chain should repeat its 16 rows across addresses 0–15 and 16–31.
- **panels**: the four bottom panels and two top panels should light in turn, left to right along each chain.

## Files in This Folder

- `panel_test.cpp` - Probe program (pigpio, no `simple_hub75`)
- `README.md` - This file
