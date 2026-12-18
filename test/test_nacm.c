/*
 * Unit tests — nacm layer pure mapping (RFC 8341 §3.2.3 RESTCONF→NETCONF).
 * No session, no sysrepo — rc_nacm_map_op is a pure function.
 */

#include <criterion/criterion.h>

#include "nacm.h"

Test(Nacm, options_is_none)
{
	cr_assert_eq(rc_nacm_map_op("OPTIONS", RC_NACM_TARGET_DATA),
		RC_NACM_OP_NONE, "OPTIONS data");
	cr_assert_eq(rc_nacm_map_op("OPTIONS", RC_NACM_TARGET_DATASTORE),
		RC_NACM_OP_NONE, "OPTIONS datastore");
	cr_assert_eq(rc_nacm_map_op("OPTIONS", RC_NACM_TARGET_OPERATION),
		RC_NACM_OP_NONE, "OPTIONS operation");
}

Test(Nacm, head_and_get_are_read)
{
	cr_assert_eq(rc_nacm_map_op("HEAD", RC_NACM_TARGET_DATA),
		RC_NACM_OP_READ, "HEAD data");
	cr_assert_eq(rc_nacm_map_op("GET", RC_NACM_TARGET_DATASTORE),
		RC_NACM_OP_READ, "GET datastore");
	cr_assert_eq(rc_nacm_map_op("GET", RC_NACM_TARGET_OPERATION),
		RC_NACM_OP_READ, "GET operation");
}

Test(Nacm, post_data_and_datastore_are_create)
{
	cr_assert_eq(rc_nacm_map_op("POST", RC_NACM_TARGET_DATA),
		RC_NACM_OP_CREATE, "POST data");
	cr_assert_eq(rc_nacm_map_op("POST", RC_NACM_TARGET_DATASTORE),
		RC_NACM_OP_CREATE, "POST datastore");
}

Test(Nacm, post_operation_is_execute)
{
	cr_assert_eq(rc_nacm_map_op("POST", RC_NACM_TARGET_OPERATION),
		RC_NACM_OP_EXECUTE, "POST operation");
}

Test(Nacm, put_data_is_create)
{
	cr_assert_eq(rc_nacm_map_op("PUT", RC_NACM_TARGET_DATA),
		RC_NACM_OP_CREATE, "PUT data");
}

Test(Nacm, put_datastore_and_operation_are_update)
{
	cr_assert_eq(rc_nacm_map_op("PUT", RC_NACM_TARGET_DATASTORE),
		RC_NACM_OP_UPDATE, "PUT datastore");
	cr_assert_eq(rc_nacm_map_op("PUT", RC_NACM_TARGET_OPERATION),
		RC_NACM_OP_UPDATE, "PUT operation");
}

Test(Nacm, patch_is_update)
{
	cr_assert_eq(rc_nacm_map_op("PATCH", RC_NACM_TARGET_DATA),
		RC_NACM_OP_UPDATE, "PATCH data");
	cr_assert_eq(rc_nacm_map_op("PATCH", RC_NACM_TARGET_DATASTORE),
		RC_NACM_OP_UPDATE, "PATCH datastore");
	cr_assert_eq(rc_nacm_map_op("PATCH", RC_NACM_TARGET_OPERATION),
		RC_NACM_OP_UPDATE, "PATCH operation");
}

Test(Nacm, delete_is_delete)
{
	cr_assert_eq(rc_nacm_map_op("DELETE", RC_NACM_TARGET_DATA),
		RC_NACM_OP_DELETE, "DELETE data");
	cr_assert_eq(rc_nacm_map_op("DELETE", RC_NACM_TARGET_DATASTORE),
		RC_NACM_OP_DELETE, "DELETE datastore");
	cr_assert_eq(rc_nacm_map_op("DELETE", RC_NACM_TARGET_OPERATION),
		RC_NACM_OP_DELETE, "DELETE operation");
}

Test(Nacm, unknown_and_null_are_none)
{
	cr_assert_eq(rc_nacm_map_op("FOO", RC_NACM_TARGET_DATA),
		RC_NACM_OP_NONE, "unknown method");
	cr_assert_eq(rc_nacm_map_op(NULL, RC_NACM_TARGET_DATA), RC_NACM_OP_NONE,
		"NULL method");
}
