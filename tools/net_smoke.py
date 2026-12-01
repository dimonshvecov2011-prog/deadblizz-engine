#!/usr/bin/env python3
"""Run an authoritative server and two ENet bots against localhost."""

from __future__ import annotations

import argparse
import socket
import subprocess
import sys
import time
from pathlib import Path


def free_udp_port() -> int:
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as probe:
        probe.bind(("127.0.0.1", 0))
        return int(probe.getsockname()[1])


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--server", required=True, type=Path)
    parser.add_argument("--client", required=True, type=Path)
    parser.add_argument("--scene", required=True, type=Path)
    args = parser.parse_args()

    port = free_udp_port()
    server = subprocess.Popen(
        [str(args.server), "--scene", str(args.scene), "--port", str(port), "--max-players", "4"],
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        text=True,
    )
    clients: list[subprocess.Popen[str]] = []
    try:
        time.sleep(0.25)
        if server.poll() is not None:
            output = server.communicate(timeout=1)[0]
            print("Network server exited before clients started:\n" + output, file=sys.stderr)
            return 1

        for name in ("Smoke-One", "Smoke-Two"):
            clients.append(
                subprocess.Popen(
                    [str(args.client), "127.0.0.1", str(port), name, args.scene.name],
                    stdout=subprocess.PIPE,
                    stderr=subprocess.STDOUT,
                    text=True,
                )
            )

        failures = False
        for process in clients:
            try:
                output, _ = process.communicate(timeout=40)
            except subprocess.TimeoutExpired:
                process.kill()
                output, _ = process.communicate()
                print("ENet bot timed out:\n" + output, file=sys.stderr)
                failures = True
                continue
            print(output, end="")
            if process.returncode != 0:
                failures = True

        if failures:
            print("Two-client ENet smoke test failed.", file=sys.stderr)
            return 1
        print("Two-client ENet smoke test passed.")
        return 0
    finally:
        for process in clients:
            if process.poll() is None:
                process.kill()
                process.wait()
        if server.poll() is None:
            server.terminate()
            try:
                output, _ = server.communicate(timeout=3)
            except subprocess.TimeoutExpired:
                server.kill()
                output, _ = server.communicate()
            if output:
                print("Server log:\n" + output)
        elif server.stdout is not None:
            output = server.stdout.read()
            if output:
                print("Server log:\n" + output)


if __name__ == "__main__":
    raise SystemExit(main())
