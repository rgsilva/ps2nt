#!/usr/bin/env python3
"""Host helpers for the network tests (tools/net.sh): TCP servers on this machine that NT reaches
through PCSX2's "Sockets" backend (outbound connections only; ports >= 1024: no root).

  nethost.py [--dir DIR] [--port 18079] [--size MB]

Port P ("send"): reads one request line, then sends a test file (DIR/nettest.bin, made with
SIZE MB of a known pattern if missing) and closes. A request "SIZE n" sends n bytes instead.
Port P+1 ("echo"): echoes what it gets.
Port P+2 ("ftp banner"): an FTP control connection whose 220 greeting is SIZE MB of "220-" lines:
NT's stock ftp.exe ("ftp -n -s:FILE" with "open HOST P+2") downloads them through TCP (the data
connection of active FTP needs inbound connections, which PCSX2's Sockets backend does not have).
Port P+3 (UDP "echo"): sends each datagram back (the diagnostics' UDP echo test, PS2NETECHO).
Each transfer gives one line: bytes, seconds, KB/s.
"""
import argparse, os, socket, socketserver, threading, time, sys

PAT = bytes((i * 7 + 13) & 0xff for i in range(4096))


def pattern(n):
    out = bytearray()
    while len(out) < n:
        out += PAT
    return bytes(out[:n])


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--dir", default=".")
    ap.add_argument("--port", type=int, default=18079)
    ap.add_argument("--size", type=float, default=4)
    a = ap.parse_args()
    path = os.path.join(a.dir, "nettest.bin")
    if not os.path.exists(path):
        with open(path, "wb") as f:
            f.write(pattern(int(a.size * 1048576)))
    data = open(path, "rb").read()

    def say(s):
        print("nethost: %s %s" % (time.strftime("%H:%M:%S"), s), flush=True)

    class Send(socketserver.StreamRequestHandler):
        def handle(self):
            self.request.settimeout(120)
            try:
                line = self.rfile.readline(256).decode("latin-1").strip()
            except OSError:
                line = ""
            body = data
            if line.upper().startswith("SIZE "):
                try:
                    body = pattern(int(line.split()[1]))
                except ValueError:
                    pass
            say("send: %s asks %r: %d bytes" % (self.client_address[0], line, len(body)))
            t0 = time.time()
            sent = 0
            try:
                for i in range(0, len(body), 8192):
                    self.request.sendall(body[i:i + 8192])
                    sent += len(body[i:i + 8192])
                self.request.shutdown(socket.SHUT_WR)
                while self.request.recv(4096):
                    pass
            except OSError as e:
                say("send: error after %d bytes: %s" % (sent, e))
            dt = max(time.time() - t0, 1e-6)
            say("send: %d bytes in %.2f s = %.1f KB/s" % (sent, dt, sent / 1024 / dt))

    class Echo(socketserver.BaseRequestHandler):
        def handle(self):
            n = 0
            t0 = time.time()
            while True:
                try:
                    d = self.request.recv(65536)
                except OSError:
                    break
                if not d:
                    break
                n += len(d)
                self.request.sendall(d)
            dt = max(time.time() - t0, 1e-6)
            say("echo: %d bytes in %.2f s" % (n, dt))

    banner = bytearray()
    i = 0
    while len(banner) < len(data):
        banner += b"220-ps2nt network test line %06d abcdefghijklmnopqrstuvwxyz0123456789\r\n" % i
        i += 1
    banner = bytes(banner) + b"220 ps2nt test server ready\r\n"

    class Ftp(socketserver.StreamRequestHandler):
        def handle(self):
            self.request.settimeout(300)
            t0 = time.time()
            try:
                for k in range(0, len(banner), 8192):
                    self.request.sendall(banner[k:k + 8192])
                dt = max(time.time() - t0, 1e-6)
                say("ftp: greeting %d bytes (%d lines) sent in %.2f s = %.1f KB/s" % (len(banner), i + 1, dt,
                                                                                     len(banner) / 1024 / dt))
                while True:
                    line = self.rfile.readline(512).decode("latin-1").strip()
                    if not line:
                        break
                    cmd = line.split(" ")[0].upper()
                    say("ftp: %s" % (cmd if cmd == "PASS" else line))
                    reply = {"USER": b"331 any password\r\n", "PASS": b"230 logged in\r\n",
                             "QUIT": b"221 bye\r\n", "SYST": b"215 UNIX\r\n"}.get(cmd, b"502 no\r\n")
                    self.request.sendall(reply)
                    if cmd == "QUIT":
                        break
            except OSError as e:
                say("ftp: error %s" % e)

    class Udp(socketserver.BaseRequestHandler):
        n = 0

        def handle(self):
            d, sock = self.request
            sock.sendto(d, self.client_address)
            Udp.n += 1
            if Udp.n in (1, 256) or Udp.n % 1000 == 0:
                say("udp echo: %d datagrams (last %d bytes from %s)" % (Udp.n, len(d), self.client_address[0]))

    class T(socketserver.ThreadingTCPServer):
        allow_reuse_address = True
        daemon_threads = True

    servers = [T(("0.0.0.0", a.port), Send), T(("0.0.0.0", a.port + 1), Echo), T(("0.0.0.0", a.port + 2), Ftp)]
    u = socketserver.UDPServer(("0.0.0.0", a.port + 3), Udp)
    servers.append(u)
    for s in servers:
        threading.Thread(target=s.serve_forever, daemon=True).start()
    say("listening on %d (send, %d bytes), %d (echo), %d (ftp greeting, %d bytes), udp %d (echo)" % (
        a.port, len(data), a.port + 1, a.port + 2, len(banner), a.port + 3))
    try:
        while True:
            time.sleep(3600)
    except KeyboardInterrupt:
        return 0


if __name__ == "__main__":
    sys.exit(main())
