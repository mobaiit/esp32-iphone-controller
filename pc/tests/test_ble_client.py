"""Simulate the board side of cli_proto.c and check ble_client crypto matches."""
import os
import sys

sys.path.insert(0, os.path.join(os.path.dirname(__file__), ".."))
import ble_client as bc
from cryptography.hazmat.primitives.asymmetric.x25519 import (
    X25519PrivateKey, X25519PublicKey)


def test_pair_session_and_frames():
    # client side
    c_priv = X25519PrivateKey.generate()
    c_pub = c_priv.public_key().public_bytes_raw()
    cid = os.urandom(16)
    # board side (cli_pair): info = c_pub|b_pub
    b_priv = X25519PrivateKey.generate()
    b_pub = b_priv.public_key().public_bytes_raw()
    k_board = bc.pair_key(b_priv.exchange(X25519PublicKey.from_public_bytes(c_pub)), c_pub, b_pub)
    # client derives same K; paired MAC verifies
    k_client = bc.pair_key(c_priv.exchange(X25519PublicKey.from_public_bytes(b_pub)), c_pub, b_pub)
    assert k_client == k_board
    assert bc.cli_mac(k_board, b"paired", cid) == bc.cli_mac(k_client, b"paired", cid)
    # session
    c_nonce, b_nonce = os.urandom(16), os.urandom(16)
    c2b, b2c = bc.session_keys(k_client, c_nonce, b_nonce)
    c2b_b, b2c_b = bc.session_keys(k_board, c_nonce, b_nonce)
    assert (c2b, b2c) == (c2b_b, b2c_b)
    assert bc.cli_mac(k_board, b"hello", c_nonce, b_nonce) == \
        bc.cli_mac(k_client, b"hello", c_nonce, b_nonce)
    # sealed command frame client -> board ('C'), reply board -> client ('B')
    frame = bc.seal(c2b, bc.T_DATA, b"C", 1, b"c1 ping")
    ctr, plain = bc.open_frame(c2b_b, b"C", frame)
    assert (ctr, plain) == (1, b"c1 ping")
    frame = bc.seal(b2c_b, bc.T_DATA, b"B", 1, b"r1 ok")
    ctr, plain = bc.open_frame(b2c, b"B", frame)
    assert (ctr, plain) == (1, b"r1 ok")
    # tamper fails
    bad = bytearray(frame)
    bad[6] ^= 1
    try:
        bc.open_frame(b2c, b"B", bytes(bad))
        raise AssertionError("tampered frame verified")
    except Exception:
        pass


if __name__ == "__main__":
    test_pair_session_and_frames()
    print("ok")
