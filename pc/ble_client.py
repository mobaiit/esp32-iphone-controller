#!/usr/bin/env python3
"""Direct BLE client for the ESP32 board's CLI link (no esp32agent CLI needed).

Speaks the board's existing CLI protocol (firmware/hid_bridge/cli_link.cpp +
src/cli/cli_proto.c), so it coexists with the Manina app and esp32agent:
the board keeps up to 4 paired CLI clients, this is just one more.

Protocol summary:
  - CLI identity advertises service 6e400001-...-0010 as "CLI ESP32 Agent XXXX"
    (random static address, never bonds at the BLE layer).
  - cli_in  ...0011 (write) / ...0013 (write-no-response), cli_out ...0012 (notify).
  - Pair (only while the board's pairing window is open, e.g. screen "配对"):
      -> 0x01 | X25519 client pub (32) | client id (16)
      <- 0x81 | board pub (32) | board id (6) | HMAC(K,"paired"|client id)[:16]
      K = HKDF-SHA256(salt="esp32agent-pair-v1", ikm=X25519 shared,
                      info=client pub|board pub, len=32)
  - Session:
      -> 0x02 | client id (16) | client nonce (16)
      <- 0x82 | board nonce (16) | board id (6) | HMAC(K,"hello"|cnonce|bnonce)[:16]
      keys = HKDF-SHA256(salt=cnonce|bnonce, ikm=K,
                         info="esp32agent-session-v1", len=32) -> c2b|b2c (AES-128)
  - Data frames: type(1) | ctr u32le | AES-128-GCM ct | tag(12)
      nonce = stream byte ('C' client->board ctrl, 'B' board->client ctrl)
              + 7 zero bytes + ctr u32le at offset 8; AAD = type|ctr.
      ctr starts at 1 and must be strictly sequential per stream.
      Plaintext: 'c' + "<id> <command>"  (e.g. "1 ping", "2 home", "3 move 200 0")
      Replies:   'r' + "<id> ok|err ...", status pushes: 's' + JSON.
  - Errors before/without a session: 0xE0 + ASCII reason.

Usage (on the Windows PC, via the helper's `ps` or any shell):
  py -3.12 ble_client.py scan
  py -3.12 ble_client.py pair            # board pairing window must be open
  py -3.12 ble_client.py cmd ping
  py -3.12 ble_client.py cmd home "move 200 0" click
  py -3.12 ble_client.py status          # wait for one status JSON push

Pairing state (client id + shared key K) is saved next to this script in
esp32-ble-state.json. That file is a credential: keep it on this PC only.

Requires: bleak, cryptography  (pip install bleak cryptography)
"""
import argparse
import asyncio
import hashlib
import hmac as hmac_mod
import json
import os
import struct
import sys

SVC = "6e400001-a9e8-4b1b-9c39-6d6f8a3c0010"
CLI_IN = "6e400001-a9e8-4b1b-9c39-6d6f8a3c0011"
CLI_IN_NR = "6e400001-a9e8-4b1b-9c39-6d6f8a3c0013"
CLI_OUT = "6e400001-a9e8-4b1b-9c39-6d6f8a3c0012"

T_PAIR, T_PAIRED, T_HELLO, T_WELCOME, T_DATA, T_ERROR = 0x01, 0x81, 0x02, 0x82, 0x10, 0xE0
STATE_PATH = os.path.join(os.path.dirname(os.path.abspath(__file__)), "esp32-ble-state.json")


# ---------- crypto (mirrors cli_proto.c) ----------

def hkdf(salt: bytes, ikm: bytes, info: bytes, length: int) -> bytes:
    prk = hmac_mod.new(salt, ikm, hashlib.sha256).digest()
    out, t, i = b"", b"", 1
    while len(out) < length:
        t = hmac_mod.new(prk, t + info + bytes([i]), hashlib.sha256).digest()
        out += t
        i += 1
    return out[:length]


def cli_mac(key: bytes, label: bytes, *parts: bytes) -> bytes:
    m = hmac_mod.new(key, label, hashlib.sha256)
    for p in parts:
        m.update(p)
    return m.digest()[:16]


def pair_key(shared: bytes, c_pub: bytes, b_pub: bytes) -> bytes:
    return hkdf(b"esp32agent-pair-v1", shared, c_pub + b_pub, 32)


def session_keys(k: bytes, c_nonce: bytes, b_nonce: bytes):
    okm = hkdf(c_nonce + b_nonce, k, b"esp32agent-session-v1", 32)
    return okm[:16], okm[16:]  # c2b, b2c


def _nonce(stream: bytes, ctr: int) -> bytes:
    n = bytearray(12)
    n[0] = stream[0]
    struct.pack_into("<I", n, 8, ctr)
    return bytes(n)


def seal(key: bytes, typ: int, stream: bytes, ctr: int, plain: bytes) -> bytes:
    from cryptography.hazmat.primitives.ciphers import Cipher, algorithms, modes
    hdr = bytes([typ]) + struct.pack("<I", ctr)
    enc = Cipher(algorithms.AES(key), modes.GCM(_nonce(stream, ctr))).encryptor()
    enc.authenticate_additional_data(hdr)
    ct = enc.update(plain) + enc.finalize()
    return hdr + ct + enc.tag[:12]


def open_frame(key: bytes, stream: bytes, frame: bytes):
    from cryptography.hazmat.primitives.ciphers import Cipher, algorithms, modes
    if len(frame) < 5 + 12:
        raise ValueError("short frame")
    ctr = struct.unpack_from("<I", frame, 1)[0]
    ct, tag = frame[5:-12], frame[-12:]
    dec = Cipher(algorithms.AES(key),
                 modes.GCM(_nonce(stream, ctr), tag, min_tag_length=12)).decryptor()
    dec.authenticate_additional_data(frame[:5])
    return ctr, dec.update(ct) + dec.finalize()


# ---------- BLE client ----------

class BoardError(Exception):
    pass


class BleBoard:
    def __init__(self, address=None, name_hint="CLI ESP32 Agent"):
        self.address = address
        self.name_hint = name_hint
        self.client = None
        self.inbox = asyncio.Queue()
        self.c2b = self.b2c = None
        self.tx_ctr = 0
        self.rx_ctr = 0
        self.next_id = 1
        self.status = None

    async def find(self, timeout=10.0):
        from bleak import BleakScanner
        found = {}

        def cb(dev, adv):
            uuids = [u.lower() for u in (adv.service_uuids or [])]
            if SVC in uuids or (dev.name or "").startswith(self.name_hint):
                found[dev.address] = (dev, adv)

        scanner = BleakScanner(detection_callback=cb)
        await scanner.start()
        try:
            await asyncio.sleep(timeout)
        finally:
            await scanner.stop()
        return list(found.values())

    async def connect(self, scan_timeout=10.0):
        from bleak import BleakClient
        addr = self.address
        if not addr:
            hits = await self.find(scan_timeout)
            if not hits:
                raise BoardError("board CLI identity not seen in scan "
                                 "(advertises ~250ms/s; is it powered / in range?)")
            hits.sort(key=lambda h: h[1].rssi or -999, reverse=True)
            addr = hits[0][0].address
            print(f"found {hits[0][0].name} @ {addr} rssi={hits[0][1].rssi}")
        self.client = BleakClient(addr, timeout=20.0)
        await self.client.connect()
        await self.client.start_notify(CLI_OUT, lambda _c, d: self.inbox.put_nowait(bytes(d)))
        return addr

    async def close(self):
        if self.client and self.client.is_connected:
            await self.client.disconnect()

    async def _wait_plain(self, want_type, timeout=10.0):
        deadline = asyncio.get_event_loop().time() + timeout
        while True:
            left = deadline - asyncio.get_event_loop().time()
            if left <= 0:
                raise BoardError(f"timeout waiting for frame 0x{want_type:02x}")
            frame = await asyncio.wait_for(self.inbox.get(), left)
            if frame[0] == T_ERROR:
                raise BoardError("board: " + frame[1:].decode(errors="replace"))
            if frame[0] == want_type:
                return frame[1:]
            # ignore anything else (stale status etc.)

    async def pair(self):
        from cryptography.hazmat.primitives.asymmetric.x25519 import (
            X25519PrivateKey, X25519PublicKey)
        priv = X25519PrivateKey.generate()
        c_pub = priv.public_key().public_bytes_raw()
        cid = os.urandom(16)
        await self.client.write_gatt_char(CLI_IN, bytes([T_PAIR]) + c_pub + cid, response=True)
        body = await self._wait_plain(T_PAIRED)
        if len(body) != 32 + 6 + 16:
            raise BoardError(f"bad paired frame len {len(body)}")
        b_pub, board_id, mac = body[:32], body[32:38], body[38:]
        shared = priv.exchange(X25519PublicKey.from_public_bytes(b_pub))
        key = pair_key(shared, c_pub, b_pub)
        if not hmac_mod.compare_digest(mac, cli_mac(key, b"paired", cid)):
            raise BoardError("paired MAC mismatch")
        state = {"client_id": cid.hex(), "key": key.hex(),
                 "board_id": board_id.hex(), "address": self.client.address}
        with open(STATE_PATH, "w", encoding="utf-8") as f:
            json.dump(state, f, indent=2)
        print(f"paired, board_id={board_id.hex()} state -> {STATE_PATH}")
        return state

    async def hello(self, state=None):
        if state is None:
            with open(STATE_PATH, encoding="utf-8") as f:
                state = json.load(f)
        cid, key = bytes.fromhex(state["client_id"]), bytes.fromhex(state["key"])
        c_nonce = os.urandom(16)
        await self.client.write_gatt_char(CLI_IN, bytes([T_HELLO]) + cid + c_nonce, response=True)
        body = await self._wait_plain(T_WELCOME)
        if len(body) != 16 + 6 + 16:
            raise BoardError(f"bad welcome frame len {len(body)}")
        b_nonce, board_id, mac = body[:16], body[16:22], body[22:]
        if not hmac_mod.compare_digest(mac, cli_mac(key, b"hello", c_nonce, b_nonce)):
            raise BoardError("welcome MAC mismatch")
        self.c2b, self.b2c = session_keys(key, c_nonce, b_nonce)
        self.tx_ctr = self.rx_ctr = 0
        print(f"session up, board_id={board_id.hex()}")
        return state

    async def _pump_until(self, want_id, timeout):
        """Read board frames until reply for want_id; stash status pushes."""
        deadline = asyncio.get_event_loop().time() + timeout
        while True:
            left = deadline - asyncio.get_event_loop().time()
            if left <= 0:
                raise BoardError(f"timeout waiting reply id={want_id}")
            frame = await asyncio.wait_for(self.inbox.get(), left)
            if frame[0] == T_ERROR:
                raise BoardError("board: " + frame[1:].decode(errors="replace"))
            if frame[0] != T_DATA:
                continue
            ctr, plain = open_frame(self.b2c, b"B", frame)
            if ctr != self.rx_ctr + 1:
                raise BoardError(f"rx counter gap {self.rx_ctr} -> {ctr}, reconnect")
            self.rx_ctr = ctr
            kind, text = plain[:1], plain[1:].decode(errors="replace")
            if kind == b"s":
                self.status = text
                continue
            if kind == b"r":
                rid, _, rest = text.partition(" ")
                if int(rid) == want_id:
                    return rest
            # other kinds/lines: ignore

    async def cmd(self, command, timeout=15.0):
        cid = self.next_id
        self.next_id += 1
        self.tx_ctr += 1
        frame = seal(self.c2b, T_DATA, b"C", self.tx_ctr, b"c" + f"{cid} {command}".encode())
        await self.client.write_gatt_char(CLI_IN, frame, response=True)
        return await self._pump_until(cid, timeout)

    async def wait_status(self, timeout=10.0):
        # status pushes arrive on their own; piggyback a ping to keep session warm
        if self.status:
            return self.status
        task = asyncio.ensure_future(self.cmd("ping", timeout))
        deadline = asyncio.get_event_loop().time() + timeout
        while asyncio.get_event_loop().time() < deadline:
            if self.status:
                task.cancel()
                return self.status
            await asyncio.sleep(0.1)
        await task
        return self.status


async def amain(args):
    board = BleBoard(address=args.address)
    try:
        if args.action == "scan":
            hits = await board.find(args.timeout)
            for dev, adv in hits:
                print(dev.name, dev.address, "rssi", adv.rssi)
            if not hits:
                print("no board CLI identity seen")
            return 0
        await board.connect(args.timeout)
        if args.action == "pair":
            await board.pair()
            await board.hello()
            print("ping ->", await board.cmd("ping"))
        elif args.action == "cmd":
            await board.hello()
            for c in args.commands:
                print(c, "->", await board.cmd(c))
        elif args.action == "status":
            await board.hello()
            print(await board.wait_status())
        return 0
    finally:
        await board.close()


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("action", choices=["scan", "pair", "cmd", "status"])
    ap.add_argument("commands", nargs="*", help="for cmd: e.g. ping home 'move 200 0' click")
    ap.add_argument("--address", help="BLE address (skip scan)")
    ap.add_argument("--timeout", type=float, default=10.0)
    args = ap.parse_args()
    if args.action == "cmd" and not args.commands:
        ap.error("cmd needs at least one command")
    try:
        return asyncio.run(amain(args))
    except BoardError as e:
        print("error:", e, file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
