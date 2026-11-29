#!/usr/bin/env python3
"""Add latency between two Caster instances on one machine.

Start the host first (it listens on all interfaces), then this relay on the same
port bound to a LAN address, then point the client at that LAN address:

    cccaster.v3.1.exe -n 46318                      # host
    python3 scripts/delay_relay.py 192.168.1.5 46318 --delay 20
    cccaster.v3.1.exe -n 192.168.1.5:46318          # client

The client sends both its TCP control connection and its UDP data to the LAN
address. The relay holds the more specific bind there, delays every packet by
--delay ms (+ up to --jitter ms) in each direction and forwards it to the host on
127.0.0.1. The host's UDP socket opens after the client connects, and Caster sets
SO_REUSEADDR, so it can still bind the same port on all interfaces.
"""

import argparse
import asyncio
import random
import socket
import time


class Delay:
    def __init__(self, delay_ms, jitter_ms, loss):
        self.delay = delay_ms / 1000.0
        self.jitter = jitter_ms / 1000.0
        self.loss = loss / 100.0

    def sample(self):
        return self.delay + (random.uniform(0, self.jitter) if self.jitter else 0.0)

    def dropped(self):
        return self.loss and random.random() < self.loss


class OrderedSender:
    """Delays a byte stream without reordering it."""

    def __init__(self, loop, delay, write):
        self.loop, self.delay, self.write, self.last = loop, delay, write, 0.0

    def send(self, data):
        due = max(time.monotonic() + self.delay.sample(), self.last)
        self.last = due
        self.loop.call_at(self.loop.time() + (due - time.monotonic()), self.write, data)


async def pipe(reader, sender, closer):
    try:
        while data := await reader.read(65536):
            sender.send(data)
    finally:
        sender.loop.call_later(sender.delay.delay + sender.delay.jitter + 0.01, closer)


async def tcp_client(delay, host_port, client_reader, client_writer):
    loop = asyncio.get_running_loop()
    host_reader, host_writer = await asyncio.open_connection("127.0.0.1", host_port)
    print(f"tcp: {client_writer.get_extra_info('peername')} connected", flush=True)
    up = OrderedSender(loop, delay, host_writer.write)
    down = OrderedSender(loop, delay, client_writer.write)
    await asyncio.gather(pipe(client_reader, up, host_writer.close), pipe(host_reader, down, client_writer.close),
                         return_exceptions=True)
    print("tcp: closed", flush=True)


class UdpRelay:
    """Plain sockets, not asyncio datagram transports: those drop empty datagrams,
    and Caster's keepalive is an empty datagram."""

    def __init__(self, loop, delay, sock, host_port):
        self.loop, self.delay, self.sock, self.host = loop, delay, sock, ("127.0.0.1", host_port)
        self.upstreams = {}  # client address -> socket talking to the host
        self.counts = {"client->host": 0, "host->client": 0}
        loop.add_reader(sock, self.from_client)

    def later(self, sock, data, addr, direction):
        if self.delay.dropped():
            return
        self.counts[direction] += 1
        self.loop.call_later(self.delay.sample(), sock.sendto, data, addr)

    def from_client(self):
        data, addr = self.sock.recvfrom(65536)
        upstream = self.upstreams.get(addr)
        if upstream is None:
            upstream = self.upstreams[addr] = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
            upstream.setblocking(False)
            upstream.bind(("127.0.0.1", 0))
            self.loop.add_reader(upstream, self.from_host, upstream, addr)
            print(f"udp: {addr} started", flush=True)
        self.later(upstream, data, self.host, "client->host")

    def from_host(self, upstream, client_addr):
        data, _ = upstream.recvfrom(65536)
        self.later(self.sock, data, client_addr, "host->client")


async def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("address", help="LAN address to listen on (not 127.0.0.1)")
    parser.add_argument("port", type=int, help="the host's port")
    parser.add_argument("--delay", type=float, default=20, help="one-way delay in ms (default 20)")
    parser.add_argument("--jitter", type=float, default=0, help="extra random one-way delay in ms (default 0)")
    parser.add_argument("--loss", type=float, default=0, help="UDP packet loss percentage (default 0)")
    args = parser.parse_args()

    loop = asyncio.get_running_loop()
    delay = Delay(args.delay, args.jitter, args.loss)

    udp = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    udp.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    udp.setblocking(False)
    udp.bind((args.address, args.port))
    relay = UdpRelay(loop, delay, udp, args.port)

    server = await asyncio.start_server(lambda r, w: tcp_client(delay, args.port, r, w), args.address, args.port,
                                        reuse_address=True)
    print(f"relay {args.address}:{args.port} -> 127.0.0.1:{args.port}, "
          f"{args.delay} ms +{args.jitter} ms jitter one way, {args.loss}% loss", flush=True)

    async def report():
        while True:
            await asyncio.sleep(10)
            print("udp packets: " + ", ".join(f"{k} {v}" for k, v in relay.counts.items()), flush=True)

    async with server:
        await asyncio.gather(server.serve_forever(), report())


if __name__ == "__main__":
    asyncio.run(main())
