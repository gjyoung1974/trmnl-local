#!/usr/bin/env python3
"""Serves the output of a command to the TRMNL.

    tools/server.py [--port 8080] COMMAND [ARG...]

Every GET, whatever the path, runs the command and answers with what it
printed. Nothing from the request reaches the command. The server listens on
all interfaces, so anyone on the network can read the page.
"""
import argparse
import subprocess
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer


class Handler(BaseHTTPRequestHandler):
    command_line = []

    def do_GET(self):
        try:
            body = subprocess.run(
                self.command_line, stdout=subprocess.PIPE, timeout=10, check=True
            ).stdout
            status = 200
        except (OSError, subprocess.SubprocessError) as e:
            body = f"{e}\n".encode()
            status = 500
        self.send_response(status)
        self.send_header("Content-Type", "text/plain; charset=utf-8")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--port", type=int, default=8080)
    parser.add_argument("command", nargs=argparse.REMAINDER, help="command that prints the page")
    args = parser.parse_args()
    if not args.command:
        parser.error("give the command that prints the page")
    Handler.command_line = args.command
    print(f"serving `{' '.join(args.command)}` on port {args.port}")
    ThreadingHTTPServer(("", args.port), Handler).serve_forever()


if __name__ == "__main__":
    main()
