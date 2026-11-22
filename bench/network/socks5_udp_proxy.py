"""Minimal SOCKS5 UDP ASSOCIATE proxy for QUIC/HTTP3 tests.

TCP control: SOCKS5 greeting (no-auth), UDP ASSOCIATE.
UDP relay: IPv4 client datagrams are wrapped/unwrapped per RFC 1928.
"""

import argparse
import asyncio
import socket
import struct


class UdpRelay(asyncio.DatagramProtocol):
    def __init__(self):
        self.transport = None
        self.client = None
        self._pending = []

    def connection_made(self, transport):
        self.transport = transport

    def datagram_received(self, data, addr):
        if self.client is None or addr == self.client:
            target = self._parse_client(data)
            if target is not None:
                self.client = addr
                host, port, payload = target
                self.transport.sendto(payload, (host, port))
            return
        # Response from a target: wrap with its IPv4 source address.
        if self.client is None or len(data) < 1:
            return
        if addr[0].count(":") > 0:
            return
        header = b"\x00\x00\x00\x01" + socket.inet_aton(addr[0]) + struct.pack(
            "!H", addr[1]
        )
        self.transport.sendto(header + data, self.client)

    @staticmethod
    def _parse_client(data):
        if len(data) < 10 or data[0] != 0 or data[1] != 0 or data[2] != 0:
            return None
        if data[3] != 1:
            return None
        host = socket.inet_ntoa(data[4:8])
        port = struct.unpack("!H", data[8:10])[0]
        return host, port, data[10:]


async def handle(reader, writer):
    try:
        header = await reader.readexactly(2)
        if header[0] != 5:
            return
        methods = await reader.readexactly(header[1])
        if 0 not in methods:
            writer.write(b"\x05\xff")
            await writer.drain()
            return
        writer.write(b"\x05\x00")
        await writer.drain()

        request = await reader.readexactly(4)
        if request[0] != 5 or request[1] != 3:
            writer.write(b"\x05\x07\x00\x01\x00\x00\x00\x00\x00\x00")
            await writer.drain()
            return
        atyp = request[3]
        if atyp == 1:
            await reader.readexactly(4 + 2)
        elif atyp == 3:
            length = (await reader.readexactly(1))[0]
            await reader.readexactly(length + 2)
        elif atyp == 4:
            await reader.readexactly(16 + 2)
        else:
            return

        loop = asyncio.get_running_loop()
        transport, _ = await loop.create_datagram_endpoint(
            UdpRelay, local_addr=("127.0.0.1", 0)
        )
        relay = transport.get_extra_info("sockname")
        writer.write(
            b"\x05\x00\x00\x01"
            + socket.inet_aton("127.0.0.1")
            + struct.pack("!H", relay[1])
        )
        await writer.drain()
        print("SOCKS5 UDP", relay[1], flush=True)
        while True:
            chunk = await reader.read(4096)
            if not chunk:
                break
        transport.close()
    except (asyncio.IncompleteReadError, ConnectionResetError):
        pass
    finally:
        writer.close()


async def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("port", nargs="?", type=int, default=0)
    args = parser.parse_args()
    server = await asyncio.start_server(handle, "127.0.0.1", args.port)
    port = server.sockets[0].getsockname()[1]
    print("PORT", port, flush=True)
    async with server:
        await server.serve_forever()


if __name__ == "__main__":
    asyncio.run(main())
