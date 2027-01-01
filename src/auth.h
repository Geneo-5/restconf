///
/// auth — JWT bearer validation (libjwt).
///
/// Profile: doc/jwt-profile.md (decisions of 2026-12-16). Symmetric key in a
/// Linux keyring (root + one sub-keyring per issuer, selection by the unverified
/// "iss" claim, re-read on every validation). Build-time option
/// RESTCONF_JWT_KEYRING=OFF selects a test-only file backend (CI) — never for
/// production. Claims "iss", "sub", "exp" are required; identity = "sub". Any
/// validation failure is a uniform 401 — no detail is leaked to the caller.
///
/// This layer is the only one that sees jwt_* / keyutils / json-c for tokens.
///

#ifndef RESTCONF_AUTH_H
#define RESTCONF_AUTH_H

/// Verified identity extracted from a validated token. All fields are owned
/// by the caller (strdup'd) and must be released with rc_identity_free().
typedef struct {
	char *sub;      /* subject — the identity handed to NACM */
	char *iss;      /* issuer — available for audit and mapping */
	char *alg;      /* verified algorithm, e.g. "HS256" */
	uint32_t nc_id; /* owner claim "nc-id": per-edit-session id
	                    (doc/jwt-profile.md);
	                 * 0 when absent — pushed as the netopeer2 orig_data
	                 *   chunk #1 */
} rc_identity_t;

/// Parse and verify an "Authorization: Bearer <token>" header value.
/// Returns 0 on success with *identity filled (caller frees), -1 on any
/// failure — signature, format, size, claims, key selection alike.
int rc_auth_validate(const char *authorization, rc_identity_t *identity);

void rc_identity_free(rc_identity_t *identity);

#endif
