/*
 * restconf - RESTCONF server (RFC 8040, RFC 8527) over h2c, backed by sysrepo.
 *
 * TLS is terminated by the reverse proxy in front of this process; this
 * server speaks HTTP/2 Cleartext only and never holds certificates.
 *
 * Skeleton: entry point only. Layers not implemented yet:
 *   1. nghttp2 h2c listener
 *   2. JWT bearer validation (libjwt; profile to be defined with the user)
 *   3. NACM enforcement (sysrepo sr_nacm_*, RFC 8341)
 *   4. sysrepo sessions (edit-config / running data, RFC 8527 datastores)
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
