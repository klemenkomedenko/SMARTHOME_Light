#!/usr/bin/env python3
"""Control the lights by sending a fixed 20-byte packet to the ESP32.

Usage:
    python lights_walk.py on
    python lights_walk.py off
    python lights_walk.py walk            # Enter = turn off current light, light the next one (64 steps)
    python lights_walk.py --hex "4B 02 0F ... 0D"   # send exact bytes
    python lights_walk.py                 # interactive: type on / off / walk / q
    python lights_walk.py on --port 3333 --tcp
"""

import argparse
import socket
import struct
import time

DEST_IP = "192.168.0.122"
DEST_PORT = 5000  # must match UDP_PORT in the ESP32 sketch

HEADER = (0x4B, 0x02, 0x0F)
TERMINATOR = 0x0D

# 64-bit words are sent lowest byte first (matches the button packet).
# ALL OFF (as you described): first word all ones, second word all zeros.
# ON for the plain "on" command is still a GUESS (both words as the captured
# button packet 0x00BFFFFFFDF70000). Use --hex to send any exact packet.
ON_WORDS = (0x00BFFFFFFDF70000, 0x00BFFFFFFDF70000)
OFF_WORDS = (0xFFFFFFFFFFFFFFFF, 0x0000000000000000)

# --- walk mode settings ---------------------------------------------------
# ASSUMPTIONS (change if your lights behave differently):
#   * ALL OFF  = OFF_WORDS above: word1 all ones, word2 all zeros
#   * one light ON = both 64-bit words carry the same single-bit value
#     ACTIVE_HIGH = True (default): only the walking bit is 1
#     ACTIVE_HIGH = False: only the walking bit is 0
ACTIVE_HIGH = True
WALK_STEPS = 64
STEP_DELAY = 0.05  # seconds between the "turn off" and the "turn on" packet
MASK64 = (1 << 64) - 1


def build(words):
    # "<" = little-endian: each 64-bit word goes out lowest byte first,
    # which matches the packet the button sends.
    return struct.pack("<3B2QB", *HEADER, *words, TERMINATOR)


PAYLOADS = {"on": build(ON_WORDS), "off": build(OFF_WORDS)}


def send(payload, ip, port, tcp, wait_reply=True):
    if tcp:
        with socket.create_connection((ip, port), timeout=5) as sock:
            sock.sendall(payload)
        print(f"Sent {payload.hex(' ').upper()} via TCP to {ip}:{port}")
        return
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sock:
        sock.settimeout(1.0)  # how long to wait for the FPGA reply
        sock.sendto(payload, (ip, port))
        print(f"Sent {payload.hex(' ').upper()} via UDP to {ip}:{port}")
        if not wait_reply:
            return
        try:
            reply, addr = sock.recvfrom(1024)
            print(f"Reply from {addr[0]}:{addr[1]}: {reply.hex(' ').upper()}")
        except socket.timeout:
            print("No reply within 1 s")


def light_packet(bit):
    """Packet with only `bit` lit, or the all-off packet when bit is None."""
    if bit is None:
        return build(OFF_WORDS)  # word1 all ones, word2 all zeros
    word = (1 << bit) if ACTIVE_HIGH else (MASK64 ^ (1 << bit))
    return build((word, word))  # both 64-bit words carry the same value


def walk(ip, port, tcp):
    print(f"Enter = turn off current light and light the next one ({WALK_STEPS} steps). Ctrl+C = stop.")
    current = None
    try:
        for step in range(WALK_STEPS):
            input(f"\nPress Enter for shift {step + 1}/{WALK_STEPS} ...")
            if current is not None:
                send(light_packet(None), ip, port, tcp, wait_reply=False)  # current light off
                time.sleep(STEP_DELAY)
            send(light_packet(step), ip, port, tcp, wait_reply=False)      # next light on
            current = step
            print(f"Counter: {step + 1}/{WALK_STEPS}  -> bit {step} (0x{1 << step:016X}) is ON")
        print(f"\nAll {WALK_STEPS} shifts done.")
    except (KeyboardInterrupt, EOFError):
        print("\nStopped.")
    finally:
        if current is not None:
            send(light_packet(None), ip, port, tcp, wait_reply=False)
            print("Light turned off.")


def main():
    parser = argparse.ArgumentParser(description="Lights control")
    parser.add_argument("state", nargs="?", choices=["on", "off", "walk"])
    parser.add_argument("--ip", default=DEST_IP)
    parser.add_argument("--port", type=int, default=DEST_PORT)
    parser.add_argument("--tcp", action="store_true", help="use TCP instead of UDP")
    parser.add_argument("--hex", help='send exactly these bytes, e.g. "4B 02 0F ... 0D"')
    args = parser.parse_args()

    if args.hex:
        send(bytes.fromhex(args.hex), args.ip, args.port, args.tcp)
        return

    if args.state == "walk":
        walk(args.ip, args.port, args.tcp)
        return
    if args.state:
        send(PAYLOADS[args.state], args.ip, args.port, args.tcp)
        return

    while True:
        cmd = input("on / off / walk / q: ").strip().lower()
        if cmd in ("q", "quit", "exit"):
            break
        if cmd == "walk":
            walk(args.ip, args.port, args.tcp)
        elif cmd in PAYLOADS:
            try:
                send(PAYLOADS[cmd], args.ip, args.port, args.tcp)
            except OSError as e:
                print(f"Send failed: {e}")
        else:
            print("Type on, off, walk or q")


if __name__ == "__main__":
    main()
