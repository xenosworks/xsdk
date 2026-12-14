#!/usr/bin/env python3
"""The PC's side of tests/probe_netpool.c: sends to every connection on one port as fast as it is read, until the
other side closes it. Runs until stopped, or for --seconds."""

import argparse
import socket
import threading
import time

CHUNK = b"\xa5" * 65536


def log(text):
    print(f"{time.strftime('%H:%M:%S')} {text}", flush=True)


def serve(client, address):
    sent = 0
    try:
        with client:
            while True:
                sent += client.send(CHUNK)
    except OSError as error:
        log(f"{address[0]}:{address[1]}: closed after {sent} bytes ({error.__class__.__name__})")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", type=int, default=7377)
    parser.add_argument("--seconds", type=float, default=0)
    args = parser.parse_args()
    listener = socket.create_server(("0.0.0.0", args.port))
    listener.settimeout(1)
    log(f"listening on {args.port}")
    end = time.monotonic() + args.seconds if args.seconds else None
    while end is None or time.monotonic() < end:
        try:
            client, address = listener.accept()
        except socket.timeout:
            continue
        log(f"{address[0]}:{address[1]}: connected")
        threading.Thread(target=serve, args=(client, address), daemon=True).start()


if __name__ == "__main__":
    main()
