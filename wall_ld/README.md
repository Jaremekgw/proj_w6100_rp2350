# wall_ld — HLK-LD6003D radar

RP2350/W6100 firmware for the **wall-mounted** LD6003D. The driver implements
the capture-verified TF protocol used by the miniPC bridge; it is not an
MS72SF1 AT protocol. Hardware operation of this firmware and Ethernet path has
not yet been tested on the board.

## Wiring and power

The current configuration uses UART0: GP1 receives the sensor TX and GP0
transmits to its RX. Connect common ground and verify the actual board pinout
and sensor I/O levels before wiring. UART is 115200 8N1, no flow control; USB
stdio is enabled, UART stdio disabled. The LD6003D datasheet specifies a
3.1–3.5 V supply, ripple ≤50 mV and at least 1 A capacity. Verify that the
regulator can supply the module; do not assume the board's 3.3 V output can.

The configured IP is `192.168.14.224`, **also used by `ceiling_ms/config.h`**.
Give each simultaneously connected device a unique IP before deployment.
Other pins and PWM/DDP/ToF code are inherited from the clone and have not been
removed; the ToF device is disabled by default. The firmware still initializes
PWM outputs. Verify those pins and remove lighting functionality if unwanted.

## Radar protocol

On startup the firmware sends the captured `0xFFFF` handshake with ID `0x8000`,
then incrementing-ID `0x0201` commands `0x02`, `0x06`, `0x08` (request areas,
enable point-cloud display, enable target display). These change the sensor's
reporting state and are not reverted on shutdown. They do not change detection
zones, sensitivity or trigger speed. Outgoing header fields are big-endian;
control values are 32-bit little-endian. Header and payload use the captured
XOR-complement checksum. The parser bounds payloads at 4096 bytes.

The observed `0x0A04` target and `0x0A08` point-cloud layout is count followed
by `<fffii` 20-byte records; it is based on the tested miniPC monitor, not a
fully specified vendor format. Four 32-bit values in `0x0A0A` report area
states. Invalid frames and payloads are counted rather than guessed.

## Telnet control

Connect to port 5000 and send complete commands (the shared TCP CLI does not
assemble fragmented lines):

```text
radar status
radar areas
radar cloud on       # or off
radar targets on     # or off
radar sensitivity read
radar sensitivity high   # also low / medium
radar speed read
radar speed fast         # also slow / medium
radar delay
```

Sensitivity and speed read commands wait asynchronously for a new sensor report
and print its value and label, or a timeout after 2 seconds. The TF reports do
not include a request ID, so an unsolicited report of the same type cannot be
distinguished from a reply. Other successful sends are **not** sensor acknowledgements.
`radar status` also shows the latest settings (0 low/slow, 1 medium, 2 high/fast;
-1 means no report yet). The displayed counts are the
last reports; their age is shown in milliseconds. They do not imply current
presence after communication stops. The ring-drop counter excludes hardware
FIFO overruns during long interrupt-disabled periods.

## Foxglove over Ethernet

`foxglove_bridge_ld6003d_udp.py` is a **separate network bridge** adapted from
the tested serial bridge. Run it on a computer that can reach the board:

```sh
python3 -m venv .venv-wall-foxglove
.venv-wall-foxglove/bin/python -m pip install 'foxglove-sdk>=0.31,<0.32'
.venv-wall-foxglove/bin/python wall_ld/foxglove_bridge_ld6003d_udp.py 192.168.14.224
```

Or copy the script to `sap` and use its existing `.venv-foxglove`. Do not run
another Foxglove server on the same host and TCP port 8765. The board accepts
one UDP listener on port 3000; the bridge sends `HELLO` every two seconds and
only the most recently registered client receives reports. Area reports are
requested again when a listener registers, rate-limited to once per 8 seconds.
`--areas sensor|config|both|none` and `--area-config FILE` control overlays;
the JSON format is the same as the miniPC serial bridge's example. Overlays do
not configure the radar. Run `--help` for other options.

Connect the Foxglove SDK live source to the host's port 8765. Enable
`/ld6003d/targets`, `/ld6003d/point_cloud`, `/ld6003d/areas` and select the
`radar` display frame. The identity `world`→`radar` transform is for display,
not a measured mounting pose. For points try Flat color and a larger point size.
The host server defaults to `0.0.0.0` with no authentication/TLS. Use a trusted
LAN or `--host 127.0.0.1` plus an SSH tunnel. UDP packets have no authentication;
registering a new client replaces the previous listener.

Each UDP datagram contains `LD6F`, a little-endian 32-bit frame sequence,
16-bit fragment offset and 16-bit total TF frame length, then up to 1024 bytes
of the original validated TF frame. Lost fragments discard the frame; there is
no retransmission. The bridge bounds and expires incomplete reassemblies and
validates TF checksums again. The WIZnet `sendto` implementation waits for send
completion; prolonged network/ARP stalls can delay the cooperative loop and cause
UART FIFO/ring overruns. Monitor `radar status` and test with the real hardware.

## Build and tests

```sh
cmake --build build --target wall_ld
cc -std=c11 -Wall -Wextra -Werror -Iwall_ld/tests/stubs -Iwall_ld -Icommon/network wall_ld/ld6003d_cli.c wall_ld/tests/test_ld6003d_cli.c -o /tmp/test-ld6003-cli && /tmp/test-ld6003-cli
cc -std=c11 -Wall -Wextra -Werror -Iwall_ld wall_ld/ld6003d_parser.c wall_ld/tests/test_ld6003d_parser.c -o /tmp/test-ld6003 && /tmp/test-ld6003
.venv-wall-foxglove/bin/python -m unittest discover -s wall_ld/tests -p test_ld6003d_udp.py -v
```

Use `build/wall_ld/wall_ld.bin` for OTA, after checking IP and partition layout.
The target currently embeds the root `w6100_partitions.json`. No physical board
or OTA update was exercised by these tests.
