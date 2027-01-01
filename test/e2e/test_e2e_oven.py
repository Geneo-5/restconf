"""E2E gate: discovery, oven config/state and oven RPCs over HTTPS/2.

All paths use full module names in JSON and XPath (never YANG prefixes —
AGENTS.md). The oven module (urn:sysrepo:oven) is served by the sysrepo
plugin under sysrepo-plugind; reads go through /data (RFC 8527 §3.1,
read-only), writes through /ds/ietf-datastores:<datastore>.

One test is xfail(strict): it encodes the correct RFC behaviour for a
path where the server currently misbehaves (recorded in
doc/roadmap/groups/01-tests.md, point e2e-gate). A fix turns it into a
strict XPASS failure, forcing the marker to be dropped.
"""

import pytest

YANG_JSON = "application/yang-data+json"
OVEN_CONFIG = "/data/oven:oven"
OVEN_STATE = "/data/oven:oven-state"
RUNNING_OVEN = "/ds/ietf-datastores:running/oven:oven"
CANDIDATE_OVEN = "/ds/ietf-datastores:candidate/oven:oven"
OPERATIONS = "/operations"
OP_INSERT_FOOD = (
    "/ds/ietf-datastores:operational/operations/oven:insert-food"
)
OP_REMOVE_FOOD = (
    "/ds/ietf-datastores:operational/operations/oven:remove-food"
)


def _node(body: dict, name: str) -> dict:
    assert name in body, f"{name} missing from {sorted(body)}"
    return body[name]


def _get(client, auth, url, **kw):
    return client.get(url, headers={**auth, "Accept": YANG_JSON}, **kw)


def test_host_meta_is_public(client, api_url):
    resp = client.get(f"{api_url.rsplit('/', 1)[0]}/.well-known/host-meta")
    assert resp.status_code == 200


def test_root_discovery_requires_token(client, api_url, auth):
    assert client.get(api_url).status_code == 401
    resp = client.get(api_url, headers=auth)
    assert resp.status_code == 200
    assert resp.headers["content-type"].startswith(YANG_JSON)
    body = resp.json()
    assert "ietf-restconf:restconf" in body
    assert body["ietf-restconf:restconf"]["yang-library-version"]


def test_oven_config_defaults(client, api_url, auth):
    resp = _get(
        client, auth, f"{api_url}{OVEN_CONFIG}?with-defaults=report-all"
    )
    assert resp.status_code == 200
    oven = _node(resp.json(), "oven:oven")
    assert isinstance(oven["turned-on"], bool)
    assert isinstance(oven["temperature"], int)
    assert 0 <= oven["temperature"] <= 250


def test_oven_config_candidate_put_roundtrip(client, api_url, auth):
    resp = client.put(
        f"{api_url}{CANDIDATE_OVEN}/temperature",
        headers={**auth, "Content-Type": YANG_JSON, "Accept": YANG_JSON},
        json={"oven:oven": {"temperature": 42}},
    )
    assert resp.status_code == 204, resp.text
    got = _get(client, auth, f"{api_url}{CANDIDATE_OVEN}?with-defaults=trim")
    assert got.status_code == 200
    assert _node(got.json(), "oven:oven")["temperature"] == 42


def test_oven_config_running_put_roundtrip(client, api_url, auth):
    resp = client.put(
        f"{api_url}{RUNNING_OVEN}/temperature",
        headers={**auth, "Content-Type": YANG_JSON, "Accept": YANG_JSON},
        json={"oven:oven": {"temperature": 42}},
    )
    assert resp.status_code == 204, resp.text
    got = _get(client, auth, f"{api_url}{RUNNING_OVEN}?with-defaults=trim")
    assert _node(got.json(), "oven:oven")["temperature"] == 42


def test_oven_state_is_plugin_supplied(client, api_url, auth):
    resp = _get(client, auth, f"{api_url}{OVEN_STATE}")
    assert resp.status_code == 200
    state = _node(resp.json(), "oven:oven-state")
    assert isinstance(state["food-inside"], bool)
    assert isinstance(state["temperature"], int)


def test_oven_state_is_read_only(client, api_url, auth):
    resp = client.put(
        f"{api_url}{OVEN_STATE}",
        headers={**auth, "Content-Type": YANG_JSON, "Accept": YANG_JSON},
        json={"oven:oven-state": {"food-inside": True}},
    )
    assert resp.status_code in (400, 405, 409), resp.text


def test_operations_discovery_lists_oven_rpcs(client, api_url, auth):
    resp = _get(client, auth, f"{api_url}{OPERATIONS}")
    assert resp.status_code == 200
    assert "oven:insert-food" in resp.text
    assert "oven:remove-food" in resp.text


@pytest.mark.xfail(
    reason="RPC invocation answers 400: the body is parsed as a data "
    "tree, not as an RPC (probe: e2e-gate tranche 1)",
    strict=True,
)
def test_insert_food_rpc_then_state(client, api_url, auth):
    resp = client.post(
        f"{api_url}{OP_INSERT_FOOD}",
        headers={**auth, "Content-Type": YANG_JSON, "Accept": YANG_JSON},
        json={"oven:insert-food": {"input": {"oven:time": "now"}}},
    )
    assert resp.status_code in (200, 204), resp.text
    state = _get(client, auth, f"{api_url}{OVEN_STATE}")
    assert _node(state.json(), "oven:oven-state")["food-inside"] is True


def test_remove_food_rpc_is_reachable(client, api_url, auth):
    """remove-food has no input; dispatch must not answer 404/405."""
    resp = client.post(
        f"{api_url}{OP_REMOVE_FOOD}",
        headers={**auth, "Content-Type": YANG_JSON, "Accept": YANG_JSON},
    )
    assert resp.status_code not in (404, 405), resp.text


def test_unauthenticated_put_rejected_and_state_unchanged(
    client, api_url, auth
):
    before = _get(
        client, auth, f"{api_url}{RUNNING_OVEN}?with-defaults=report-all"
    ).json()
    resp = client.put(
        f"{api_url}{RUNNING_OVEN}/temperature",
        headers={"Content-Type": YANG_JSON, "Accept": YANG_JSON},
        json={"oven:oven": {"temperature": 1}},
    )
    assert resp.status_code == 401
    after = _get(
        client, auth, f"{api_url}{RUNNING_OVEN}?with-defaults=report-all"
    ).json()
    assert after == before


if __name__ == "__main__":  # pragma: no cover
    raise SystemExit(pytest.main([__file__, "-q"]))
