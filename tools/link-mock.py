#!/usr/bin/env python3
"""A stand-in for Astra's daemon on its Astra Link socket (AstraPlugins spec/games/link-v1.md), for checking a game's
Link client without Astra: no signed catalogue, no launcher. Python 3.9+, standard library only.

It listens on 127.0.0.1 at a random port (path /link, subprotocol astra-link.1, no Origin, Host exactly
127.0.0.1:<port> - the daemon's handshake checks), writes a link file as Astra's launcher would (a one-time token for
one integration, 10 minutes to connect), and plays the daemon's part of the protocol: the first hello spends the token
and is answered welcome{granted, limits, resume}; a reconnect resumes with the last resume (rotated at every welcome)
while no other session of the integration is live; events and the context only as granted, at most 2 events and 1
context a second (token buckets as rates.rs: events in bursts of 5), 50 messages a second, 4 KiB an event, 2 KiB the context; a ping every 10 s, 30 s of silence closes.
Every message from the game is written as one JSON line to --log (and to stdout with --verbose).

    py tools/link-mock.py --link-file <profile>/link/astra-link.json --integration astra.cyberpunk2077
        [--granted '{"events":["player_died"],"context":true,"speaks":true}'] [--log link-mock.jsonl]
        [--drop-after 5] [--call-after 3] [--grants-after 8 '{...}'] [--end-after 20 game_exited] [--exit-after 60]
        [--calls-from calls.txt]
--calls-from: a file it reads every half second; each line added to it is one call to the live session, `<tool>
[<args as one JSON object>]` by the tool's declared name (sent as game_0123abcd_<tool>, the daemon's exposed form) - a
live check calls the game's tools one by one, at the moment it chooses.

What it does NOT do that the daemon does: check data against the integration's schemas, turns, tools, the consent
digest, the catalogue. It is for the client's side of the wire.
"""
import argparse
import asyncio
import base64
import hashlib
import json
import os
import secrets
import struct
import sys
import time

GUID = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"
SUBPROTOCOL = "astra-link.1"
EVENT_WORDS = {"session_started", "session_ended", "player_hurt", "player_fell", "player_died", "player_revived",
               "goal_reached", "work_ended"}


def now_ms():
    return int(time.time() * 1000)


class Bucket:
    """A token bucket as the daemon's (astra-daemon games/link/rates.rs): `burst` at once, refilled at `per_second`."""

    def __init__(self, burst, per_second):
        self.burst = burst
        self.per_second = per_second
        self.tokens = burst
        self.at = None

    def allow(self, t):
        if self.at is not None:
            self.tokens = min(self.burst, self.tokens + (t - self.at) * self.per_second)
        self.at = t
        if self.tokens < 1:
            return False
        self.tokens -= 1
        return True


class MockDaemon:
    def __init__(self, link_file, integration, granted, log_path=None, verbose=False, ping_every=10.0, silence=30.0):
        self.link_file = link_file
        self.integration = integration
        self.granted = granted
        self.log_path = log_path
        self.verbose = verbose
        self.ping_every = ping_every
        self.silence = silence
        self.token = secrets.token_hex(32)
        self.token_spent = False
        self.resume = None
        self.live_conn = None
        self.conns = 0
        self.port = 0
        self.records = []
        self.writers = {}
        self.server = None
        # per installed integration, never per session: a resume does not start the counts afresh (rates.rs)
        self.rates = {"all": Bucket(50, 50), "event": Bucket(5, 2), "context": Bucket(1, 1), "quiet": Bucket(2, 2),
                      "world": Bucket(1, 1)}

    # ---- the record --------------------------------------------------------------------------------------------

    def record(self, conn, kind, **fields):
        r = {"at": now_ms(), "conn": conn, "kind": kind}
        r.update(fields)
        self.records.append(r)
        line = json.dumps(r, ensure_ascii=False)
        if self.log_path:
            with open(self.log_path, "a", encoding="utf-8") as f:
                f.write(line + "\n")
        if self.verbose:
            print(line, flush=True)

    # ---- the link file -----------------------------------------------------------------------------------------

    def write_link_file(self, expires_in_ms=600000):
        os.makedirs(os.path.dirname(os.path.abspath(self.link_file)), exist_ok=True)
        body = {"schema": 1, "url": f"ws://127.0.0.1:{self.port}/link", "token": self.token, "integration": self.integration,
                "game": "mock", "issued_unix_ms": now_ms(), "expires_unix_ms": now_ms() + expires_in_ms}
        tmp = self.link_file + ".tmp"
        with open(tmp, "w", encoding="utf-8") as f:
            json.dump(body, f)
        os.replace(tmp, self.link_file)  # atomically, as the launcher does

    # ---- WebSocket ---------------------------------------------------------------------------------------------

    @staticmethod
    async def read_frame(reader):
        head = await reader.readexactly(2)
        opcode = head[0] & 0x0F
        masked = head[1] & 0x80
        size = head[1] & 0x7F
        if size == 126:
            size = struct.unpack(">H", await reader.readexactly(2))[0]
        elif size == 127:
            size = struct.unpack(">Q", await reader.readexactly(8))[0]
        if size > 128 * 1024:
            raise ValueError("frame too large")
        mask = await reader.readexactly(4) if masked else b"\0\0\0\0"
        data = bytearray(await reader.readexactly(size))
        for i in range(len(data)):
            data[i] ^= mask[i & 3]
        return opcode, bytes(data), bool(masked)

    @staticmethod
    def frame(opcode, data):
        n = len(data)
        if n < 126:
            head = bytes([0x80 | opcode, n])
        elif n < 65536:
            head = bytes([0x80 | opcode, 126]) + struct.pack(">H", n)
        else:
            head = bytes([0x80 | opcode, 127]) + struct.pack(">Q", n)
        return head + data

    async def send(self, conn, obj):
        w = self.writers.get(conn)
        if w is None:
            return
        text = json.dumps(obj, separators=(",", ":"))
        self.record(conn, "sent", msg=obj)
        w.write(self.frame(0x1, text.encode("utf-8")))
        await w.drain()

    async def handshake(self, reader, writer, conn):
        raw = await asyncio.wait_for(reader.readuntil(b"\r\n\r\n"), 5)
        lines = raw.decode("latin-1").split("\r\n")
        request = lines[0]
        headers = {}
        for l in lines[1:]:
            if ":" in l:
                k, v = l.split(":", 1)
                headers[k.strip().lower()] = v.strip()
        refuse = None
        if request != "GET /link HTTP/1.1":
            refuse = "path"
        elif "origin" in headers:
            refuse = "origin"
        elif headers.get("host") != f"127.0.0.1:{self.port}":
            refuse = "host"
        elif SUBPROTOCOL not in [p.strip() for p in headers.get("sec-websocket-protocol", "").split(",")]:
            refuse = "subprotocol"
        elif "sec-websocket-key" not in headers:
            refuse = "key"
        if refuse:
            self.record(conn, "handshake_refused", why=refuse, request=request, headers=headers)
            writer.write(b"HTTP/1.1 400 Bad Request\r\nContent-Length: 0\r\n\r\n")
            await writer.drain()
            return False
        accept = base64.b64encode(hashlib.sha1((headers["sec-websocket-key"] + GUID).encode()).digest()).decode()
        writer.write(("HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                      f"Sec-WebSocket-Accept: {accept}\r\nSec-WebSocket-Protocol: {SUBPROTOCOL}\r\n\r\n").encode())
        await writer.drain()
        self.record(conn, "handshake", headers=headers)
        return True

    # ---- the protocol ------------------------------------------------------------------------------------------

    async def on_hello(self, conn, m):
        if m.get("integration") != self.integration:
            await self.send(conn, {"t": "error", "code": "not_granted"})
            return False
        token, resume = m.get("token"), m.get("resume")
        if token is not None:
            if token != self.token or self.token_spent:
                await self.send(conn, {"t": "error", "code": "not_granted"})
                return False
            self.token_spent = True
        elif resume is not None:
            if resume != self.resume or self.live_conn is not None:
                await self.send(conn, {"t": "error", "code": "not_granted"})
                return False
        else:
            await self.send(conn, {"t": "error", "code": "bad_schema"})
            return False
        self.resume = secrets.token_hex(16)  # every welcome rotates it
        self.live_conn = conn
        await self.send(conn, {"t": "welcome", "granted": self.granted,
                               "limits": {"max_message_bytes": 65536, "max_messages_per_second": 50},
                               "resume": self.resume})
        return True

    async def on_live(self, conn, m, raw_len):
        rates = self.rates
        t = m.get("t")
        now = time.monotonic()
        # world{alone:false} takes the game tools away: it passes whatever the rate (rates.rs, link-v1.md §4 "Bursts")
        not_alone = t == "world" and m.get("alone") is False
        if not rates["all"].allow(now) and not not_alone:
            await self.send(conn, {"t": "error", "code": "rate_limited"})
            return
        if t == "event":
            name = m.get("name")
            if raw_len > 4096:
                await self.send(conn, {"t": "error", "code": "too_large"})
            elif name not in EVENT_WORDS:
                await self.send(conn, {"t": "error", "code": "unknown_event"})
            elif name not in self.granted.get("events", []):
                await self.send(conn, {"t": "error", "code": "not_granted"})
            elif not isinstance(m.get("data"), dict):
                await self.send(conn, {"t": "error", "code": "bad_schema"})
            elif not rates["event"].allow(now):
                await self.send(conn, {"t": "error", "code": "rate_limited"})
        elif t == "context":
            if raw_len > 2048:
                await self.send(conn, {"t": "error", "code": "too_large"})
            elif not self.granted.get("context"):
                await self.send(conn, {"t": "error", "code": "not_granted"})
            elif not isinstance(m.get("data"), dict):
                await self.send(conn, {"t": "error", "code": "bad_schema"})
            elif not rates["context"].allow(now):
                await self.send(conn, {"t": "error", "code": "rate_limited"})
        elif t == "quiet":
            if not isinstance(m.get("on"), bool):
                await self.send(conn, {"t": "error", "code": "bad_schema"})
            elif not rates["quiet"].allow(now):
                await self.send(conn, {"t": "error", "code": "rate_limited"})
        elif t == "world":
            # wire.rs: not a boolean is no world at all; alone:true at most once a second
            if not isinstance(m.get("alone"), bool):
                await self.send(conn, {"t": "error", "code": "bad_schema"})
            elif m["alone"] and not rates["world"].allow(now):
                await self.send(conn, {"t": "error", "code": "rate_limited"})
        elif t == "result":
            # wire.rs: an id and ok; over 16 KiB the call gets bad_result (recorded, no error to the game)
            if raw_len > 16 * 1024:
                self.record(conn, "result_oversized", id=m.get("id"))
            elif not isinstance(m.get("id"), str) or not isinstance(m.get("ok"), bool):
                await self.send(conn, {"t": "error", "code": "bad_schema"})

    async def serve(self, reader, writer):
        self.conns += 1
        conn = self.conns
        self.writers[conn] = writer
        try:
            if not await self.handshake(reader, writer, conn):
                return
            live = False
            heard = time.monotonic()
            next_ping = time.monotonic() + self.ping_every
            while True:
                timeout = 5.0 - (time.monotonic() - heard) if not live else max(0.05, next_ping - time.monotonic())
                try:
                    opcode, data, masked = await asyncio.wait_for(self.read_frame(reader), max(0.05, timeout))
                except asyncio.TimeoutError:
                    if not live:
                        self.record(conn, "no_hello_in_time")
                        return
                    if time.monotonic() - heard >= self.silence:
                        self.record(conn, "silent")
                        return
                    writer.write(self.frame(0x9, b""))
                    await writer.drain()
                    next_ping = time.monotonic() + self.ping_every
                    continue
                heard = time.monotonic()
                if not masked:
                    self.record(conn, "unmasked_frame")
                    return
                if opcode == 0x8:
                    self.record(conn, "client_closed")
                    return
                if opcode == 0xA:
                    self.record(conn, "pong")
                    continue
                if opcode == 0x9:
                    writer.write(self.frame(0xA, data))
                    continue
                if opcode != 0x1:
                    continue
                try:
                    m = json.loads(data.decode("utf-8"))
                except ValueError:
                    self.record(conn, "unreadable", raw=data.decode("utf-8", "replace")[:200])
                    continue
                self.record(conn, "got", msg=m, bytes=len(data))
                if not live:
                    if not isinstance(m, dict) or m.get("t") != "hello":
                        await self.send(conn, {"t": "error", "code": "bad_schema"})
                        return
                    if not await self.on_hello(conn, m):
                        return
                    live = True
                    continue
                if isinstance(m, dict):
                    await self.on_live(conn, m, len(data))
        except (asyncio.IncompleteReadError, ConnectionError, asyncio.TimeoutError, ValueError) as e:
            self.record(conn, "connection_error", error=type(e).__name__)
        finally:
            if self.live_conn == conn:
                self.live_conn = None
            self.writers.pop(conn, None)
            try:
                writer.close()
            except Exception:
                pass
            self.record(conn, "closed")

    # ---- the script --------------------------------------------------------------------------------------------

    async def drop_live(self):
        conn = self.live_conn
        w = self.writers.get(conn)
        if w is not None:
            self.record(conn, "drop")
            w.transport.abort()

    async def end_live(self, reason):
        # an end kills both tokens (link-v1.md §3): nothing resumes it
        self.token_spent = True
        self.resume = None
        conn = self.live_conn
        if conn is not None:
            await self.send(conn, {"t": "end", "reason": reason})
            w = self.writers.get(conn)
            if w is not None:
                w.close()

    async def call_live(self, tool="game_0123abcd_where_am_i", args=None):
        if self.live_conn is not None:
            await self.send(self.live_conn, {"t": "call", "id": "call-" + secrets.token_hex(4), "tool": tool, "args": args or {}})

    async def grants_live(self, granted):
        self.granted = granted
        if self.live_conn is not None:
            await self.send(self.live_conn, {"t": "grants", "granted": granted})

    async def start(self):
        self.server = await asyncio.start_server(self.serve, "127.0.0.1", 0)
        self.port = self.server.sockets[0].getsockname()[1]
        self.write_link_file()
        self.record(0, "listening", port=self.port, link_file=self.link_file)

    async def stop(self):
        if self.server is not None:
            self.server.close()
            await self.server.wait_closed()


async def calls_from(d, path):
    """Each line added to `path` is one call: `<tool> [<args JSON>]`."""
    done = 0
    while True:
        try:
            with open(path, encoding="utf-8") as f:
                lines = [ln.strip() for ln in f.read().splitlines()]
        except OSError:
            lines = []
        for line in lines[done:]:
            if line:
                name, _, rest = line.partition(" ")
                try:
                    a = json.loads(rest) if rest.strip() else {}
                except ValueError:
                    print(f"link-mock: --calls-from: not JSON args: {rest!r}", flush=True)
                    continue
                print(f"link-mock: call {name} {json.dumps(a)}", flush=True)
                await d.call_live("game_0123abcd_" + name, a)
        done = max(done, len(lines))
        await asyncio.sleep(0.5)


async def main_async(args):
    d = MockDaemon(args.link_file, args.integration, json.loads(args.granted), args.log, args.verbose)
    await d.start()
    print(f"link-mock: listening on 127.0.0.1:{d.port}, link file {args.link_file}", flush=True)
    t0 = time.monotonic()
    plan = []
    if args.call_after is not None:
        plan.append((args.call_after, lambda: d.call_live()))
    if args.drop_after is not None:
        plan.append((args.drop_after, lambda: d.drop_live()))
    if args.grants_after is not None:
        g = json.loads(args.grants_after[1])
        plan.append((float(args.grants_after[0]), lambda: d.grants_live(g)))
    if args.end_after is not None:
        plan.append((float(args.end_after[0]), lambda: d.end_live(args.end_after[1])))
    if args.calls_from:
        asyncio.ensure_future(calls_from(d, args.calls_from))
    plan.sort(key=lambda p: p[0])
    for at, act in plan:
        await asyncio.sleep(max(0.0, at - (time.monotonic() - t0)))
        await act()
    await asyncio.sleep(max(0.0, args.exit_after - (time.monotonic() - t0)))
    await d.stop()


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--link-file", required=True)
    p.add_argument("--integration", required=True)
    p.add_argument("--granted", default='{"tools":[],"triggers":[],"events":["session_started","session_ended","player_hurt",'
                                        '"player_died","player_revived","goal_reached"],"context":true,"skill":true,"speaks":true}')
    p.add_argument("--log")
    p.add_argument("--verbose", action="store_true")
    p.add_argument("--call-after", type=float)
    p.add_argument("--drop-after", type=float)
    p.add_argument("--grants-after", nargs=2, metavar=("SECONDS", "JSON"))
    p.add_argument("--end-after", nargs=2, metavar=("SECONDS", "REASON"))
    p.add_argument("--exit-after", type=float, default=3600)
    p.add_argument("--calls-from")
    args = p.parse_args()
    try:
        asyncio.run(main_async(args))
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    sys.exit(main())
