#!/usr/bin/env python3
"""Turn the lights on or off by sending a fixed 20-byte packet to the ESP32.

Usage:
    python lights_on_off.py on
    python lights_on_off.py off
    python lights_on_off.py            # interactive: type on / off / q
    python lights_on_off.py on --port 3333 --tcp
"""

import argparse
import socket
import struct

DEST_IP = "192.168.0.122"
DEST_PORT = 5000  # must match the port your ESP32 firmware listens on

HEADER = (0x4B, 0x02, 0x0F)
TERMINATOR = 0x0D

# Packet captured from your button press (verified):
#   4B 02 0F 00 00 F7 FD FF FF BF 00 00 00 00 00 00 00 00 00 0D
# = word1 0x00BFFFFFFDF70000, word2 0, 64-bit words sent lowest byte first.
# ASSUMPTION: I stored that packet as OFF. ON is a GUESS (both words set).
# Capture the other button state and either edit these lines or use --hex.
ON_WORDS = (0x00BFFFFFFDF70000, 0x00BFFFFFFDF70000)
OFF_WORDS = (0x00BFFFFFFDF70000, 0x0000000000000000)


def build(words):
    # "<" = little-endian: each 64-bit word goes out lowest byte first,
    # which matches the packet the button sends.
    return struct.pack("<3B2QB", *HEADER, *words, TERMINATOR)


PAYLOADS = {"on": build(ON_WORDS), "off": build(OFF_WORDS)}


def send(payload, ip, port, tcp):
    if tcp:
        with socket.create_connection((ip, port), timeout=5) as sock:
            sock.sendall(payload)
    else:
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sock:
            sock.settimeout(1.0)  # how long to wait for the FPGA reply
            sock.sendto(payload, (ip, port))
            print(f"Sent {payload.hex(' ').upper()} via UDP to {ip}:{port}")
            try:
                reply, addr = sock.recvfrom(1024)
                print(f"Reply from {addr[0]}:{addr[1]}: {reply.hex(' ').upper()}")
            except socket.timeout:
                print("No reply within 1 s")
        return
    print(f"Sent {payload.hex(' ').upper()} via TCP to {ip}:{port}")


def main():
    parser = argparse.ArgumentParser(description="Lights on/off")
    parser.add_argument("state", nargs="?", choices=["on", "off"])
    parser.add_argument("--ip", default=DEST_IP)
    parser.add_argument("--port", type=int, default=DEST_PORT)
    parser.add_argument("--tcp", action="store_true", help="use TCP instead of UDP")
    parser.add_argument("--hex", help='send exactly these bytes, e.g. "4B 02 0F ... 0D"')
    args = parser.parse_args()

    if args.hex:
        send(bytes.fromhex(args.hex), args.ip, args.port, args.tcp)
        return

    if args.state:
        send(PAYLOADS[args.state], args.ip, args.port, args.tcp)
        return

    while True:
        cmd = input("on / off / q: ").strip().lower()
        if cmd in ("q", "quit", "exit"):
            break
        if cmd in PAYLOADS:
            try:
                send(PAYLOADS[cmd], args.ip, args.port, args.tcp)
            except OSError as e:
                print(f"Send failed: {e}")
        else:
            print("Type on, off or q")


if __name__ == "__main__":
    main()