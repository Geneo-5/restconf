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

## AFL++ (second engine, long soaks)

`scripts/afl-fuzz.sh` rebuilds the same five harnesses with
`afl-clang-fast` (coverage instrumentation, ASan+UBSan, standalone
`main` from `fuzz/fuzz_afl.h` under `-DAFL_STANDALONE`) and runs
`afl-fuzz` against copies of the versioned corpora in
`build-afl/in/`, findings in `build-afl/out/<name>/`. libFuzzer is
the fast gate; AFL++ (havoc/mOpt, dictionaries in `fuzz/dict/`) is
the periodic soak. Not in CI.

```sh
scripts/afl-fuzz.sh bind 60           # one harness, foreground
scripts/afl-fuzz.sh auth 600 daemon   # background soak, 10 min,
                                       # log in build-afl/afl-auth.log
scripts/afl-fuzz.sh all 300           # everything, sequentially
```

Smoke (2027-01-01, AFL++ 5.03c): bind/media/query 10 s, auth 15 s,
parse 15 s — all clean, 0 crashes. Pitfalls found and documented in
the script: `-m none` (a memory cap starves ASan's shadow memory and
the fork server aborts before any input), `symbolize=0` in
`ASAN_OPTIONS`, and Python mutators are imported by module name via
`PYTHONPATH` + `AFL_PYTHON_MODULE`.

### Auth mutator and the crypto boundary

`fuzz_auth` without help mostly dies at libjwt's signature check, so
`fuzz/mutators/auth_mutator.py` (AFL Python mutator) makes mutated
tokens *well-formed*: `fuzz()` mutates claims semantically (sub,
exp, iss, nc-id, alg, typ) and `post_process()` — which runs after
every mutation, built-in havoc included — recomputes the
HMAC-SHA256 signature with the known test-only key
(`test-keys/issuer-a`, same hex as `test_auth.c`) when the input is
still a plausible HS256 token for `issuer-a` whose signature decodes
to exactly 32 bytes. Two invariants keep this honest:

- **Crypto is never fuzzed or reimplemented by the mutator.** Only
  the signature of an already-mutated signing input is recomputed;
  libjwt's verification (the code under test) still decides
  acceptance, and post-verification claim handling is what the
  re-signed tokens reach. Never point the mutator at a production
  keyring.
- **Bad-signature coverage is preserved.** Mutations that break the
  signature's length or base64url alphabet are not re-signed, and
  non-`issuer-a` tokens keep their stale signature (key selection
  must reject them). Verified: 300 fuzzed seeds, all issuer-a/HS256
  outputs HMAC-valid, the rest left unsigned.
