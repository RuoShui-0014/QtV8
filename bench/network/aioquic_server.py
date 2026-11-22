"""鏈湴 HTTP/3 娴嬭瘯鏈嶅姟绔紙aioquic锛夛紝鐢ㄤ簬楠岃瘉 network/quic_client銆?
鐢ㄦ硶: python aioquic_server.py [port]
"""

import asyncio
import datetime
import os
import sys
import time

from cryptography import x509
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import rsa
from cryptography.x509.oid import NameOID

from aioquic.asyncio import serve
from aioquic.tls import SessionTicket
from aioquic.h3.connection import H3_ALPN, H3Connection
from aioquic.h3.events import DatagramReceived, HeadersReceived
from aioquic.quic.configuration import QuicConfiguration
from aioquic.quic.events import ConnectionTerminated, HandshakeCompleted
from aioquic.asyncio.protocol import QuicConnectionProtocol

# 打印对端 QUIC transport parameters，用于 Chrome / lsquic 指纹对比。
from aioquic.quic.connection import QuicConnection as _QC
from aioquic.quic.connection import get_transport_parameters as _get_tp

_orig_parse_tp = _QC._parse_transport_parameters


def _parse_tp_with_dump(self, extensions, from_session_ticket=False):
    try:
        print("TP", _get_tp(extensions), flush=True)
    except Exception as exc:  # noqa: BLE001
        print("TP_ERR", repr(exc), flush=True)
    return _orig_parse_tp(self, extensions, from_session_ticket)


_QC._parse_transport_parameters = _parse_tp_with_dump

# 打印 QUIC ClientHello 的扩展顺序/密码套件/分组/sigalgs，用于指纹对比。
from aioquic import tls as _tls

_orig_pull_extensions = _tls.pull_extensions


def _dump_pull_extensions(buf, func):
    types = []

    def wrapped(extension_type, length):
        types.append(extension_type)
        func(extension_type, length)

    _orig_pull_extensions(buf, wrapped)
    print("CH_EXT_ORDER", types, flush=True)


_tls.pull_extensions = _dump_pull_extensions

_orig_pull_client_hello = _tls.pull_client_hello


def _dump_client_hello(buf):
    hello = _orig_pull_client_hello(buf)
    print(
        "CH",
        "ciphers=", hello.cipher_suites,
        "groups=", hello.supported_groups,
        "sigalgs=", hello.signature_algorithms,
        "versions=", hello.supported_versions,
        "alpn=", hello.alpn_protocols,
        "other_ext=", [t for t, _ in hello.other_extensions],
        flush=True,
    )
    for ext_type, ext_value in hello.other_extensions:
        print(
            "CH_OTHER",
            ext_type,
            len(ext_value),
            ext_value[:48].hex(),
            flush=True,
        )
    return hello


_tls.pull_client_hello = _dump_client_hello


def make_cert() -> tuple[bytes, bytes]:
    key = rsa.generate_private_key(public_exponent=65537, key_size=2048)
    subject = issuer = x509.Name(
        [x509.NameAttribute(NameOID.COMMON_NAME, "localhost")]
    )
    now = datetime.datetime.now(datetime.timezone.utc)
    cert = (
        x509.CertificateBuilder()
        .subject_name(subject)
        .issuer_name(issuer)
        .public_key(key.public_key())
        .serial_number(x509.random_serial_number())
        .not_valid_before(now - datetime.timedelta(days=1))
        .not_valid_after(now + datetime.timedelta(days=365))
        .add_extension(
            x509.SubjectAlternativeName(
                [x509.DNSName("localhost"), x509.IPAddress(__import__("ipaddress").ip_address("127.0.0.1"))]
            ),
            critical=False,
        )
        .sign(key, hashes.SHA256())
    )
    return (
        cert.public_bytes(serialization.Encoding.PEM),
        key.private_bytes(
            serialization.Encoding.PEM,
            serialization.PrivateFormat.TraditionalOpenSSL,
            serialization.NoEncryption(),
        ),
    )


class H3ServerProtocol(QuicConnectionProtocol):
    def __init__(self, *args, **kwargs):
        super().__init__(*args, **kwargs)
        self._http = H3Connection(self._quic)
        self._masque_stream = None

    def datagram_received(self, data, addr):
        if addr != getattr(self, "_last_peer", None):
            print("PEER", addr, flush=True)
            self._last_peer = addr
        super().datagram_received(data, addr)

    def quic_event_received(self, event):
        print("EVENT", type(event).__name__, getattr(event, "stream_id", None), len(getattr(event, "data", b"")), flush=True)
        if isinstance(event, HandshakeCompleted):
            print("HSK", "resumed=", event.session_resumed, "early=", event.early_data_accepted, flush=True)
        if isinstance(event, ConnectionTerminated):
            print("connection terminated", event.error_code, event.reason_phrase, flush=True)
            return
        for h3_event in self._http.handle_event(event):
            if isinstance(h3_event, DatagramReceived):
                print("MASQUE_DGRAM", len(h3_event.data), flush=True)
                if self._masque_stream is not None:
                    def _echo(payload):
                        self._quic.send_datagram_frame(
                            b"\x00\x00" + payload[1:]
                        )
                        self.transmit()
                        print("MASQUE_ECHO", len(payload), flush=True)
                    self._loop.call_later(0.2, _echo, h3_event.data)
                continue
            if isinstance(h3_event, HeadersReceived):
                print("HEADERS", h3_event.stream_id, h3_event.headers, flush=True)
                headers = dict(h3_event.headers)
                if headers.get(b":method") == b"CONNECT":
                    print("MASQUE_CONNECT", headers.get(b":path"),
                          headers.get(b":protocol"), flush=True)
                    self._http.send_headers(
                        h3_event.stream_id, [(b":status", b"200")],
                        end_stream=False,
                    )
                    self._masque_stream = h3_event.stream_id
                    continue
                if any(k == b":path" and v == b"/hang" for k, v in h3_event.headers):
                    print("HANG", h3_event.stream_id, flush=True)
                    return
                if any(k == b":path" and v == b"/redirect" for k, v in h3_event.headers):
                    self._http.send_headers(
                        stream_id=h3_event.stream_id,
                        headers=[
                            (b":status", b"302"),
                            (b"location", b"/"),
                            (b"content-length", b"0"),
                        ],
                        end_stream=True,
                    )
                    continue
                if any(k == b":path" and v == b"/big" for k, v in h3_event.headers):
                    payload = b"x" * (4 * 1024 * 1024)
                    headers = [
                        (b":status", b"200"),
                        (b"content-type", b"application/octet-stream"),
                        (b"content-length", str(len(payload)).encode()),
                    ]
                    self._http.send_headers(
                        stream_id=h3_event.stream_id, headers=headers
                    )
                    self._http.send_data(
                        stream_id=h3_event.stream_id, data=payload,
                        end_stream=True,
                    )
                    continue
                headers = [
                    (b":status", b"200"),
                    (b"content-type", b"text/plain"),
                    (b"content-length", b"2"),
                ]
                self._http.send_headers(stream_id=h3_event.stream_id, headers=headers)
                self._http.send_data(stream_id=h3_event.stream_id, data=b"ok", end_stream=True)


async def main():
    port = int(sys.argv[1]) if len(sys.argv) > 1 else 0
    cert_pem, key_pem = make_cert()
    cert_path = "aioquic_cert.pem"
    key_path = "aioquic_key.pem"
    with open(cert_path, "wb") as f:
        f.write(cert_pem)
    with open(key_path, "wb") as f:
        f.write(key_pem)

    config = QuicConfiguration(is_client=False, alpn_protocols=H3_ALPN)
    config.max_datagram_frame_size = 65536
    config.load_cert_chain(cert_path, key_path)

    tickets = {}

    def ticket_key(name):
        return name.decode() if isinstance(name, bytes) else name

    def fetch_ticket(server_name):
        ticket = tickets.get("any") or tickets.get(ticket_key(server_name))
        print("FETCH", server_name, ticket is not None, flush=True)
        return ticket

    def store_ticket(ticket):
        key = ticket_key(ticket.server_name)
        tickets[key] = ticket
        tickets["localhost"] = ticket
        tickets["127.0.0.1"] = ticket
        tickets["any"] = ticket
        print("TICKET", ticket.server_name, flush=True)

    server = await serve(
        "127.0.0.1",
        port,
        configuration=config,
        create_protocol=H3ServerProtocol,
        session_ticket_fetcher=fetch_ticket,
        session_ticket_handler=store_ticket,
    )
    print("PORT", server._transport.get_extra_info("sockname")[1], flush=True)
    await asyncio.Future()


if __name__ == "__main__":
    asyncio.run(main())
