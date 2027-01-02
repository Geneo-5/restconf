"""Shared fixtures for the e2e gate (scripts/e2e-gate.sh).

Topology, started by the runner script before pytest launches:

    pytest --https/2--> HAProxy (TLS, self-signed) --h2c--> restconf
                                                            |
                                                       sysrepo-plugind
                                                        (oven plugin)

Configuration via environment variables set by the runner:
RESTCONF_E2E_BASE_URL (default https://127.0.0.1), RESTCONF_E2E_ROOT
(default /restconf), RESTCONF_E2E_PORT (default 18443).

JWTs are minted in-process with the stdlib only (HMAC-SHA256), using the
same key material as the Criterion tests: the hex secret written by
scripts/e2e-gate.sh to <workdir>/test-keys/<hex(iss)>/HS256_key-1, read by the server
through the file keyring backend (RESTCONF_JWT_KEYRING=OFF). The subject
is the sysrepo NACM recovery user (SR_NACM_RECOVERY_USER="root"), which
has unrestricted access — the dev repo carries no NACM rules.
"""

from __future__ import annotations

import base64
import hashlib
import hmac
import json
import os
import ssl
import time

import httpx
import pytest

# Same 32 bytes as TEST_KEY in the C tests (test/test_datastores.c).
KEY_HEX = "00112233445566778899aabbccddeeff" * 2
ISSUER = "issuer-a"
SUBJECT = "root"  # sysrepo NACM recovery user
AUDIENCE = "restconf"


def _b64url(data: bytes) -> str:
    return base64.urlsafe_b64encode(data).rstrip(b"=").decode("ascii")


def mint_jwt(exp_seconds: int = 600) -> str:
    """Mint a HS256 JWT accepted by the file-backend keyring."""
    now = int(time.time())
    header = {"alg": "HS256", "typ": "at+jwt", "kid": "key-1"}
    payload = {
        "iss": ISSUER,
        "sub": SUBJECT,
        "aud": AUDIENCE,
        "iat": now,
        "exp": now + exp_seconds,
    }
    signing_input = ".".join(
        [
            _b64url(json.dumps(header, separators=(",", ":")).encode()),
            _b64url(json.dumps(payload, separators=(",", ":")).encode()),
        ]
    )
    signature = hmac.new(
        bytes.fromhex(KEY_HEX), signing_input.encode(), hashlib.sha256
    ).digest()
    return f"{signing_input}.{_b64url(signature)}"


@pytest.fixture(scope="session")
def base_url() -> str:
    return os.environ.get("RESTCONF_E2E_BASE_URL", "https://127.0.0.1")


@pytest.fixture(scope="session")
def root() -> str:
    return os.environ.get("RESTCONF_E2E_ROOT", "/restconf")


@pytest.fixture(scope="session")
def api_url(base_url: str, root: str) -> str:
    return f"{base_url}{root}"


@pytest.fixture(scope="session")
def token() -> str:
    return mint_jwt()


@pytest.fixture(scope="session")
def auth(token: str) -> dict:
    return {"Authorization": f"Bearer {token}"}


@pytest.fixture()
def client() -> httpx.Client:
    """HTTP/2 client trusting only the proxy's self-signed certificate.

    scripts/e2e-gate.sh exports RESTCONF_E2E_CA_FILE pointing at the
    throwaway CA it generated; verify=False is only the fallback when
    the gate did not set it (never against a public endpoint).
    """
    ca = os.environ.get("RESTCONF_E2E_CA_FILE")
    verify = ssl.create_default_context(cafile=ca) if ca else False
    with httpx.Client(http2=True, verify=verify, timeout=10.0) as c:
        yield c
