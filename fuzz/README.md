# Fuzzing — deserialization surfaces

libFuzzer harnesses, one per deserialization block (roadmap point
`fuzz-serialization`, group `01-tests`). Local only: **not in CI**
(owner decision, 2027-01-01) — run manually before merging changes
to a covered parser, and on a schedule. Build: `scripts/fuzz.sh`.

## Blocs

| Harness | Entrée | Fonctions | Corpus |
|---|---|---|---|
| `fuzz_bind.c` | `--bind` / `bind` config | `rc_http_parse_bind` | `corpus/bind/` |
| `fuzz_media.c` | `Content-Type`, `Accept`, `with-defaults` | `rc_encode_select_input`, `rc_encode_select_output`, `rc_encode_wd_flag` | `corpus/media/` |
| `fuzz_query.c` | query string, `point`, `If-Match`/`If-None-Match` | `rc_router_api_parse_query`, `rc_router_parse_mutation_query`, `rc_router_edit_query_allowed`, `rc_store_uri_point`, `rc_router_etag_matches*` | `corpus/query/` |
| `fuzz_auth.c` | `Authorization: Bearer <token>` | `rc_auth_validate` (file keyring, `test-keys/`, run from repo root) | `corpus/auth/` |
| `fuzz_parse.c` | edit-config / RPC bodies (JSON + XML) | `rc_encode_parse` + tree probes | `corpus/parse/` |

Selector byte: several harnesses take the first input byte as an
entry-point selector (documented in each file); corpus seeds carry
it. `fuzz_parse` uses a real libyang context (`ietf-netconf-acm`,
`ietf-yang-library`, `ietf-restconf`); the strict parse lives in
prebuilt libyang, so libFuzzer coverage counts only the
`rc_encode_parse` wrapper and probes — the harness's value is the
ASan/UBSan net over our code, not library coverage.

## Invariants

No crash, no ASan/UBSan report (leaks included), malformed input
rejected cleanly (`-1`, or `0` for the ETag matchers), outputs
bounded by the caps passed. A crash leaves a reproducer under
`build-fuzz/crashes/<name>/` — fix the bug; do not delete the
reproducer silently.

## Run

```sh
scripts/fuzz.sh            # all harnesses, 20000 runs each
scripts/fuzz.sh parse 100000   # one harness, custom run count
```

First campaign (2027-01-01, clang 21, ASan+UBSan): 5 harnesses ×
20000 runs, no crash, no sanitizer report. `fuzz_parse` valid-seed
path verified separately (ctx loads, parse succeeds, tree freed).
