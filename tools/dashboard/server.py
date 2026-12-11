#!/usr/bin/env python3
"""Cab display for CoDriver RT: relays telemetryd's datagrams to a web page.

  server.py [--udp 47500] [--http 8088]      then open http://127.0.0.1:8088

telemetryd on the QNX target sends JSON datagrams (vehicle, clocks, speaker
state every 200 ms, plus each service event). This server keeps the latest
state and the last 300 events and streams everything to the page with
server-sent events. Standard library only; it only listens on localhost.
"""
import argparse, collections, json, os, queue, socket, threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

HERE = os.path.dirname(os.path.abspath(__file__))
state = {}
events = collections.deque(maxlen=300)
clients = []
lock = threading.Lock()


def udp_loop(port):
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.bind(("127.0.0.1", port))   # QEMU user networking delivers the VM's 10.0.2.2 traffic here
    while True:
        data, _ = s.recvfrom(4096)
        try:
            msg = json.loads(data)
        except ValueError:
            continue
        if not isinstance(msg, dict):
            continue
        line = json.dumps(msg)
        with lock:
            if msg.get("src") == "state":
                state.clear()
                state.update(msg)
            else:
                events.append(line)
            for q in list(clients):
                try:
                    q.put_nowait(line)
                except queue.Full:
                    pass


class Handler(BaseHTTPRequestHandler):
    def log_message(self, *a):
        pass

    def do_GET(self):
        if self.path in ("/", "/index.html"):
            body = open(os.path.join(HERE, "index.html"), "rb").read()
            self.send_response(200)
            self.send_header("Content-Type", "text/html; charset=utf-8")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
            return
        if self.path != "/events":
            self.send_error(404)
            return
        self.send_response(200)
        self.send_header("Content-Type", "text/event-stream")
        self.send_header("Cache-Control", "no-cache")
        self.end_headers()
        q = queue.Queue(maxsize=2000)
        with lock:
            backlog = list(events) + ([json.dumps(state)] if state else [])
            clients.append(q)
        try:
            for line in backlog:
                self.wfile.write(f"data: {line}\n\n".encode())
            self.wfile.flush()
            while True:
                try:
                    line = q.get(timeout=15)
                    self.wfile.write(f"data: {line}\n\n".encode())
                except queue.Empty:
                    self.wfile.write(b": keep-alive\n\n")
                self.wfile.flush()
        except (BrokenPipeError, ConnectionResetError):
            pass
        finally:
            with lock:
                clients.remove(q)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--udp", type=int, default=47500)
    ap.add_argument("--http", type=int, default=8088)
    a = ap.parse_args()
    threading.Thread(target=udp_loop, args=(a.udp,), daemon=True).start()
    print(f"dashboard: telemetry on udp/{a.udp}, page at http://127.0.0.1:{a.http}")
    ThreadingHTTPServer(("127.0.0.1", a.http), Handler).serve_forever()


if __name__ == "__main__":
    main()
