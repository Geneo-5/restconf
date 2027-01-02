#!/usr/bin/env python3
"""AFL++ custom mutator for fuzz_auth (Authorization: Bearer <JWT>).

Crypto boundary (hard rule, do not relax): this module never mutates,
implements or weakens any crypto. It only *recomputes* the HMAC-SHA256
signature of a JWT whose header/payload were mutated, using the known
test-only key (test-keys/<hex(iss)>/HS256_<kid>, the same hex test_auth.c mints
with), so mutated tokens stay well-formed and execution reaches the
post-verification code in src/auth.c (claim extraction, nc-id checks)
instead of dying at libjwt's signature check. libjwt's verification
itself is what gets fuzzed. Never point this at a production keyring.

Mechanics (AFL++ Python API, AFL_PYTHON_MODULE):
- fuzz(): semantic mutations on decoded claims (sub, exp, iss, nc-id,
  alg, typ), then re-sign. Issuers other than issuer-a keep the old
  signature: the C side must reject them at key selection.
- post_process(): runs after *every* mutation, built-in havoc
  included. Re-signs only when the input still looks like a plausible
  HS256 token for issuer-a whose signature decodes to exactly 32
  bytes. Byte-level havoc on the signature that breaks its length or
  alphabet is left alone, so the bad-signature path keeps coverage
  (as does corpus seed 01, whose fake signature is far too short).
- splice_optout(): splicing is not needed; built-ins still run.
"""

import base64
import hashlib
import hmac
import json
import os
import random

# Same 32-byte test key as TEST_KEY in test/test_auth.c, used only as
# a fallback when test-keys/<hex(iss)>/HS256_<kid> cannot be read.
_FALLBACK_KEY_HEX = "00112233445566778899aabbccddeeff" * 2
_SUBS = ["root", "alice", "bob", "", "a" * 64, "ünïcødé", "root\n", " root"]
_ISSUERS = ["issuer-a", "issuer-b", "unknown", "ISSUER-A", ""]
_NOW = 1_700_000_000

_rng = random.Random()
_key = bytes.fromhex(_FALLBACK_KEY_HEX)


def _load_key():
    path = os.environ.get("AFL_MUTATOR_KEY_FILE", "test-keys/6973737565722d61/HS256_key-1")
    try:
        with open(path, "rb") as fh:
            return bytes.fromhex(fh.read().decode("ascii", "ignore").strip())
    except Exception:
        return bytes.fromhex(_FALLBACK_KEY_HEX)


def _b64url_encode(raw):
    return base64.urlsafe_b64encode(raw).rstrip(b"=").decode("ascii")


def _b64url_decode(seg):
    seg = seg.encode("ascii")
    seg += b"=" * (-len(seg) % 4)
    return base64.urlsafe_b64decode(seg)


def _split(buf):
    """Return (prefix, header, payload, signature) or None."""
    try:
        text = buf.decode("ascii")
    except UnicodeDecodeError:
        return None
    if text[:7].lower() != "bearer ":
        return None
    parts = text[7:].split(".")
    if len(parts) != 3 or not all(parts):
        return None
    try:
        header = json.loads(_b64url_decode(parts[0]))
        payload = json.loads(_b64url_decode(parts[1]))
    except Exception:
        return None
    if not isinstance(header, dict) or not isinstance(payload, dict):
        return None
    return text[:7], header, payload, parts[2]


def _sign(header, payload):
    signing_input = (
        _b64url_encode(json.dumps(header, separators=(",", ":")).encode())
        + "."
        + _b64url_encode(json.dumps(payload, separators=(",", ":")).encode())
    )
    sig = hmac.new(_key, signing_input.encode(), hashlib.sha256).digest()
    return signing_input + "." + _b64url_encode(sig)


def init(seed):
    global _rng, _key
    _rng = random.Random(seed)
    _key = _load_key()


def splice_optout():
    pass


def fuzz(buf, add_buf, max_size):
    parsed = _split(buf)
    if parsed is None:
        return buf
    prefix, header, payload, sig = parsed
    choice = _rng.randrange(8)
    if choice == 0:
        payload["sub"] = _rng.choice(_SUBS)
    elif choice == 1:
        payload["exp"] = _NOW + _rng.choice([-3600, -1, 0, 1, 3600, 2**31, 2**62])
    elif choice == 2:
        payload["iss"] = _rng.choice(_ISSUERS)
    elif choice == 3:
        payload["nc-id"] = _rng.choice([0, 1, 2**32 - 1, 2**32, -1, "42", "x"])
    elif choice == 4:
        header["alg"] = _rng.choice(["HS256", "HS384", "HS512", "none", "RS256"])
    elif choice == 5:
        header["typ"] = _rng.choice(["at+jwt", "jwt", "", "AT+JWT"])
    elif choice == 6:
        for claim in ("sub", "exp", "iss", "nc-id"):
            if _rng.random() < 0.5:
                payload.pop(claim, None)
    else:
        payload["aud"] = _rng.choice(["restconf", "other", ""])
    # Only issuer-a tokens are re-signed; anything else must fail at
    # key selection, exactly as a forged token would.
    if payload.get("iss") == "issuer-a" and header.get("alg") == "HS256":
        return (prefix + _sign(header, payload)).encode("ascii")[:max_size]
    signing_input = (
        _b64url_encode(json.dumps(header, separators=(",", ":")).encode())
        + "."
        + _b64url_encode(json.dumps(payload, separators=(",", ":")).encode())
    )
    return (prefix + signing_input + "." + sig).encode("ascii")[:max_size]


def post_process(buf):
    parsed = _split(buf)
    if parsed is None:
        return buf
    prefix, header, payload, sig = parsed
    if header.get("alg") != "HS256" or payload.get("iss") != "issuer-a":
        return buf
    try:
        if len(_b64url_decode(sig)) != 32:  # HS256 signature length
            return buf
    except Exception:
        return buf
    return (prefix + _sign(header, payload)).encode("ascii")


def describe(max_description_length):
    return "auth-jwt-mutator"


def deinit():
    pass
