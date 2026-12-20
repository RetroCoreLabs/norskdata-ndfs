/**
 * What one user may do with a file (ndfs_get_file_access), as SINTRAN's GFIAC (S3FS 057771B) works it out.
 *
 * Every expected answer comes from a lane-2 run or a read of the carve, named at each test; nd-lang
 * docs/measurements/s3fs-vs-ndfs-c-2026-12-19.md row 76 and the sections after it.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 1985-2026 Ronny Hansen
 */

#include "test_framework.h"
#include <ndfs/ndfs.h>
#include <stdio.h>
#include <string.h>
#include <stdint.h>

/* The directory index the tests give this pack. Any value works; the rules only compare it. */
#define DIR_IX 3u

/* Rights letters as SINTRAN's access commands write them (ndfs_parse_access_rights), for readable tests. */
static uint8_t r(const char *letters)
{
    uint8_t out = 0;
    (void)ndfs_parse_access_rights(letters, &out);
    return out;
}

/* The access word "public,friend,own", as SET-FILE-ACCESS takes it. */
static uint16_t word(const char *pub, const char *fri, const char *own)
{
    return (uint16_t)((r(pub) << NDFS_ACC_PUBLIC_SHIFT) | (r(fri) << NDFS_ACC_FRIEND_SHIFT) |
                      (r(own) << NDFS_ACC_OWN_SHIFT));
}

static int user_index_of(ndfs_filesystem_t *fs, const char *name)
{
    ndfs_user_entry_t *users = NULL;
    size_t n = 0, i;
    int found = -1;
    if (ndfs_get_users(fs, &users, &n) != NDFS_OK)
        return -1;
    for (i = 0; i < n; i++)
    {
        if (strcmp(users[i].user_name, name) == 0)
            found = users[i].user_index;
    }
    ndfs_free_users(users);
    return found;
}

static uint16_t cuser_of(ndfs_filesystem_t *fs, const char *name)
{
    return (uint16_t)((DIR_IX << 8) | (uint16_t)user_index_of(fs, name));
}

/* Lane 2 S3AC1: owner S3A, users S3B (friend, own setting R) and S3C; S3-F:DATA in S3A. */
static ndfs_filesystem_t *pack(uint16_t access)
{
    ndfs_filesystem_t *fs = NULL;
    ndfs_image_options_t opts;
    static const uint8_t one = 1;

    ndfs_image_options_init(&opts);
    opts.template_type = NDFS_TMPL_SMD_75MB;
    (void)snprintf(opts.directory_name, sizeof opts.directory_name, "%s", "ACCESS");
    if (ndfs_create_image(&fs, &opts) != NDFS_OK)
        return NULL;
    if (ndfs_add_user(fs, "S3A", 100) != NDFS_OK || ndfs_add_user(fs, "S3B", 100) != NDFS_OK ||
        ndfs_add_user(fs, "S3C", 100) != NDFS_OK ||
        ndfs_add_friend(fs, "S3A", "S3B", "R") != NDFS_OK ||
        ndfs_write_file(fs, "S3A/S3-F:DATA", &one, 1) != NDFS_OK ||
        ndfs_set_file_access(fs, "S3A/S3-F:DATA", access) != NDFS_OK)
    {
        ndfs_close(fs);
        return NULL;
    }
    return fs;
}

static uint8_t access_of(ndfs_filesystem_t *fs, const char *user, uint16_t field13b)
{
    uint8_t out = 0xFF;
    if (ndfs_get_file_access(fs, "S3A/S3-F:DATA", cuser_of(fs, user), NULL, DIR_IX, field13b,
                             &out) != NDFS_OK)
    {
        return 0xFE;
    }
    return out;
}

static int test_friend_gets_friend_group_and_own_setting(void)
{
    /* S3AC2: access RW,RW,RWACD, friend setting R. S3B read the file but got NOT WRITE ACCESS: RW AND R = R, and no
     * fall back to public RW. */
    ndfs_filesystem_t *fs = pack(word("RW", "RW", "RWACD"));
    TEST_ASSERT_NOT_NULL(fs);
    TEST_ASSERT_EQUAL(r("R"), access_of(fs, "S3B", 0));
    ndfs_close(fs);
    return 0;
}

static int test_other_user_gets_public(void)
{
    /* S3AC3: S3C, not a friend, read and wrote with public RW. */
    ndfs_filesystem_t *fs = pack(word("RW", "RW", "RWACD"));
    TEST_ASSERT_NOT_NULL(fs);
    TEST_ASSERT_EQUAL(r("RW"), access_of(fs, "S3C", 0));
    ndfs_close(fs);
    return 0;
}

static int test_owner_gets_owner_group_only(void)
{
    /* S3OW1: access RWA,RWA,R. The owner read the file but got NOT WRITE ACCESS: no fall back to public RWA. */
    ndfs_filesystem_t *fs = pack(word("RWA", "RWA", "R"));
    TEST_ASSERT_NOT_NULL(fs);
    TEST_ASSERT_EQUAL(r("R"), access_of(fs, "S3A", 0));
    ndfs_close(fs);
    return 0;
}

static int test_system_has_no_bypass(void)
{
    /* S3SY2: access N,N,RWACD. SYSTEM got NOT READ ACCESS and NOT WRITE ACCESS. */
    ndfs_filesystem_t *fs = pack(word("N", "N", "RWACD"));
    TEST_ASSERT_NOT_NULL(fs);
    TEST_ASSERT_EQUAL(0, access_of(fs, "SYSTEM", 0));
    ndfs_close(fs);
    return 0;
}

static int test_field_13b_bit_3_cuts_to_read_and_common(void)
{
    /* GFIAC 060014B BSKP ONE 30: with bit 3 of device field 13B set every group is cut to read and common. The
     * measured fields (main disc 002001B, floppy 020401B, write-protected or not) have it clear: no cut. */
    ndfs_filesystem_t *fs = pack(word("RWACD", "RWACD", "RWACD"));
    TEST_ASSERT_NOT_NULL(fs);
    TEST_ASSERT_EQUAL(r("RWACD"), access_of(fs, "S3A", 0002001u));
    TEST_ASSERT_EQUAL(r("RWACD"), access_of(fs, "S3C", 0020401u));
    TEST_ASSERT_EQUAL(r("RC"), access_of(fs, "S3A", 0002001u | 010u));
    TEST_ASSERT_EQUAL(r("R"), access_of(fs, "S3B", 010u)); /* friend setting R, then the cut */
    ndfs_close(fs);
    return 0;
}

static int test_another_directory_without_a_name_stops(void)
{
    /* The owner test compares the whole CUSER word (060021B-060027B), so S3A's user index in another directory is
     * not the owner. SINTRAN then looks him up by name (060035B-060047B); with no name given the call stops. */
    ndfs_filesystem_t *fs = pack(word("RWACD", "RWACD", "RWACD"));
    uint8_t out = 0xFF;
    uint16_t other = (uint16_t)(((DIR_IX + 1u) << 8) | (uint16_t)user_index_of(fs, "S3A"));
    TEST_ASSERT_NOT_NULL(fs);
    TEST_ASSERT_EQUAL(NDFS_ERR_OTHER_DIRECTORY,
                      ndfs_get_file_access(fs, "S3A/S3-F:DATA", other, NULL, DIR_IX, 0, &out));
    TEST_ASSERT_EQUAL(0xFF, out);
    ndfs_close(fs);
    return 0;
}

static int test_missing_file_and_null_arguments(void)
{
    ndfs_filesystem_t *fs = pack(word("R", "R", "R"));
    uint8_t out = 0;
    TEST_ASSERT_NOT_NULL(fs);
    TEST_ASSERT_EQUAL(
        NDFS_ERR_NOT_FOUND,
        ndfs_get_file_access(fs, "S3A/NONE:DATA", cuser_of(fs, "S3A"), NULL, DIR_IX, 0, &out));
    TEST_ASSERT_EQUAL(NDFS_ERR_NULL_PTR,
                      ndfs_get_file_access(NULL, "S3A/S3-F:DATA", 0, NULL, DIR_IX, 0, &out));
    TEST_ASSERT_EQUAL(NDFS_ERR_NULL_PTR,
                      ndfs_get_file_access(fs, "S3A/S3-F:DATA", 0, NULL, DIR_IX, 0, NULL));
    ndfs_close(fs);
    return 0;
}

/* A user in another directory: GUSEN takes his name, GUSEI looks it up among the in-use users of the file's
 * directory with COMPS, and GFIAC (060035B-060047B) matches the owner's friend slots against the index found. */
static uint8_t access_from_elsewhere(ndfs_filesystem_t *fs, const char *name, uint8_t index_at_home)
{
    uint8_t out = 0xFF;
    uint16_t cuser = (uint16_t)(((DIR_IX + 1u) << 8) | index_at_home);
    if (ndfs_get_file_access(fs, "S3A/S3-F:DATA", cuser, name, DIR_IX, 0, &out) != NDFS_OK)
    {
        return 0xFE;
    }
    return out;
}

static int test_another_directory_friend_is_found_by_name(void)
{
    /* S3B's index at home (77) says nothing here; his index in this directory names him in S3A's friend slot. */
    ndfs_filesystem_t *fs = pack(word("RW", "RW", "RWACD"));
    TEST_ASSERT_NOT_NULL(fs);
    TEST_ASSERT_EQUAL(r("R"), access_from_elsewhere(fs, "S3B", 77));
    ndfs_close(fs);
    return 0;
}

static int test_another_directory_owner_name_is_not_the_owner(void)
{
    /* A user called S3A elsewhere is not the owner (the whole word differs) and is no friend of S3A: public. */
    ndfs_filesystem_t *fs = pack(word("RW", "RW", "RWACD"));
    TEST_ASSERT_NOT_NULL(fs);
    TEST_ASSERT_EQUAL(r("RW"), access_from_elsewhere(fs, "S3A", (uint8_t)user_index_of(fs, "S3A")));
    ndfs_close(fs);
    return 0;
}

static int test_another_directory_needs_the_exact_name(void)
{
    /* No match, or a match only as an abbreviation (COMPS), gives public (GFIAC 060043B-060047B). */
    ndfs_filesystem_t *fs = pack(word("RW", "RWACD", "RWACD"));
    TEST_ASSERT_NOT_NULL(fs);
    TEST_ASSERT_EQUAL(r("RW"), access_from_elsewhere(fs, "NOBODY", 5));
    TEST_ASSERT_EQUAL(r("RW"), access_from_elsewhere(fs, "S3", 5));
    TEST_ASSERT_EQUAL(r("RW"), access_from_elsewhere(fs, "S3BX", 5));
    ndfs_close(fs);
    return 0;
}

static int test_another_directory_index_0_gets_public(void)
{
    /* SYSTEM is index 0 here. Made a friend of S3A, he gets the friend group from this directory, but from another
     * directory index 0 gives public (GFIAC 060043B-060047B). */
    ndfs_filesystem_t *fs = pack(word("N", "RWACD", "RWACD"));
    TEST_ASSERT_NOT_NULL(fs);
    TEST_ASSERT_EQUAL(0, user_index_of(fs, "SYSTEM"));
    TEST_ASSERT_OK(ndfs_add_friend(fs, "S3A", "SYSTEM", "RWACD"));
    TEST_ASSERT_EQUAL(r("RWACD"), access_of(fs, "SYSTEM", 0));
    TEST_ASSERT_EQUAL(0, access_from_elsewhere(fs, "SYSTEM", 0));
    ndfs_close(fs);
    return 0;
}

void run_file_access_tests(void);

void run_file_access_tests(void)
{
    TEST_SUITE_BEGIN("File access (GFIAC)");
    RUN_TEST(test_friend_gets_friend_group_and_own_setting);
    RUN_TEST(test_other_user_gets_public);
    RUN_TEST(test_owner_gets_owner_group_only);
    RUN_TEST(test_system_has_no_bypass);
    RUN_TEST(test_field_13b_bit_3_cuts_to_read_and_common);
    RUN_TEST(test_another_directory_without_a_name_stops);
    RUN_TEST(test_another_directory_friend_is_found_by_name);
    RUN_TEST(test_another_directory_owner_name_is_not_the_owner);
    RUN_TEST(test_another_directory_needs_the_exact_name);
    RUN_TEST(test_another_directory_index_0_gets_public);
    RUN_TEST(test_missing_file_and_null_arguments);
}
