/*
 * restconf - RESTCONF server (RFC 8040, RFC 8527) over h2c, backed by sysrepo.
 *
 * TLS is terminated by the reverse proxy in front of this process; this
 * server speaks HTTP/2 Cleartext only and never holds certificates.
 *
 * Skeleton: entry point only. Layers not implemented yet:
 *   1. nghttp2 h2c listener
 *   2. NACM enforcement (sysrepo sr_nacm_*, RFC 8341)
 *   3. sysrepo sessions (edit-config / running data, RFC 8527 datastores)
 *
 * JWT bearer validation lives in src/auth.c (profile: doc/jwt-profile.md).
 */

#include <stdio.h>

#ifndef RESTCONF_VERSION
#define RESTCONF_VERSION "dev"
#endif

int
main(void)
{
    printf("restconf %s (skeleton)\n", RESTCONF_VERSION);
    return 0;
}
