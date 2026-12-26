/**
 * A SINTRAN file is identified by NAME:TYPE, not by NAME alone.
 *
 * The same cases as ndfs-py tests/test_same_name_different_type.py and ndfs-ts
 * tests/same-name-different-type.test.ts. Real packs carry (TCP-IP)TCP-IP-LO-D02 as :MODE and
 * :LIST; a writer that looks at the name only puts the second file's bytes into the first.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 1985-2026 Ronny Hansen
 */

#include "test_framework.h"
#include <ndfs/ndfs.h>
#include <stdio.h>
#include <string.h>
#include <stdint.h>

static ndfs_filesystem_t *new_floppy(void)
{
    ndfs_filesystem_t *fs = NULL;
    ndfs_image_options_t opts;

    ndfs_image_options_init(&opts);
    opts.template_type = NDFS_TMPL_FLOPPY_12MB;
    snprintf(opts.directory_name, sizeof(opts.directory_name), "%s", "TESTD");
    if (ndfs_create_image(&fs, &opts) != NDFS_OK)
    {
        return NULL;
    }
    return fs;
}

static ndfs_error_t put(ndfs_filesystem_t *fs, const char *path, const char *text)
{
    return ndfs_write_file(fs, path, (const uint8_t *)text, strlen(text));
}

/* True when the file with exactly this name and type ("" for no type) holds exactly this text. */
static bool holds(ndfs_filesystem_t *fs, const char *name, const char *type, const char *text)
{
    ndfs_object_entry_t *entries = NULL;
    size_t count = 0;
    size_t i;
    int found = 0;

    if (ndfs_get_object_entries(fs, &entries, &count) != NDFS_OK)
    {
        return false;
    }
    for (i = 0; i < count; i++)
    {
        if (strcmp(entries[i].object_name, name) == 0 && strcmp(entries[i].type, type) == 0)
        {
            found++;
        }
    }
    ndfs_free_object_entries(entries);
    if (found != 1)
    {
        return false;
    }

    char path[64];
    uint8_t *data = NULL;
    size_t size = 0;
    bool same;

    snprintf(path, sizeof(path), type[0] != '\0' ? "SYSTEM/%s:%s" : "SYSTEM/%s%s", name, type);
    if (ndfs_read_file(fs, path, &data, &size) != NDFS_OK)
    {
        return false;
    }
    same = size == strlen(text) && memcmp(data, text, size) == 0;
    ndfs_free_data(data);
    return same;
}

static size_t file_count(ndfs_filesystem_t *fs)
{
    ndfs_object_entry_t *entries = NULL;
    size_t count = 0;

    if (ndfs_get_object_entries(fs, &entries, &count) != NDFS_OK)
    {
        return 0;
    }
    ndfs_free_object_entries(entries);
    return count;
}

static int test_overwriting_one_type_leaves_the_others_alone(void)
{
    ndfs_filesystem_t *fs = new_floppy();
    TEST_ASSERT_NOT_NULL(fs);
    TEST_ASSERT_OK(put(fs, "SYSTEM/AAA:LIST", "list"));
    TEST_ASSERT_OK(put(fs, "SYSTEM/AAA:MODE", "mode"));
    TEST_ASSERT_OK(put(fs, "SYSTEM/AAA:MODE", "new mode"));
    TEST_ASSERT_EQUAL(2, file_count(fs));
    TEST_ASSERT(holds(fs, "AAA", "LIST", "list"));
    TEST_ASSERT(holds(fs, "AAA", "MODE", "new mode"));
    ndfs_close(fs);
    return 0;
}

static int test_delete_respects_the_type(void)
{
    ndfs_filesystem_t *fs = new_floppy();
    TEST_ASSERT_NOT_NULL(fs);
    TEST_ASSERT_OK(put(fs, "SYSTEM/AAA:LIST", "list"));
    TEST_ASSERT_EQUAL(NDFS_ERR_NOT_FOUND, ndfs_delete_file(fs, "SYSTEM/AAA:MODE"));
    TEST_ASSERT_OK(put(fs, "SYSTEM/AAA:MODE", "mode"));
    TEST_ASSERT_OK(ndfs_delete_file(fs, "SYSTEM/AAA:MODE"));
    TEST_ASSERT_EQUAL(1, file_count(fs));
    TEST_ASSERT(holds(fs, "AAA", "LIST", "list"));
    ndfs_close(fs);
    return 0;
}

static int test_contiguous_file_does_not_collide_with_another_type(void)
{
    ndfs_filesystem_t *fs = new_floppy();
    TEST_ASSERT_NOT_NULL(fs);
    TEST_ASSERT_OK(put(fs, "SYSTEM/BBB:PROG", "prog"));
    TEST_ASSERT_OK(ndfs_create_contiguous_file(fs, "SYSTEM/BBB:DATA", 2));
    TEST_ASSERT_OK(ndfs_create_contiguous_file(fs, "SYSTEM/BBB", 2));
    TEST_ASSERT_EQUAL(NDFS_ERR_ALREADY_EXISTS, ndfs_create_contiguous_file(fs, "SYSTEM/BBB:DATA", 2));
    TEST_ASSERT_EQUAL(3, file_count(fs));
    ndfs_close(fs);
    return 0;
}

static int test_a_name_without_a_type_is_a_file_of_its_own(void)
{
    ndfs_filesystem_t *fs = new_floppy();
    TEST_ASSERT_NOT_NULL(fs);
    TEST_ASSERT_OK(put(fs, "SYSTEM/AAA:LIST", "list"));
    TEST_ASSERT_OK(put(fs, "SYSTEM/AAA", "none"));
    TEST_ASSERT(holds(fs, "AAA", "LIST", "list"));
    TEST_ASSERT(holds(fs, "AAA", "", "none"));
    TEST_ASSERT_OK(ndfs_delete_file(fs, "SYSTEM/AAA"));
    TEST_ASSERT_EQUAL(NDFS_ERR_NOT_FOUND, ndfs_delete_file(fs, "SYSTEM/AAA"));
    TEST_ASSERT_EQUAL(1, file_count(fs));
    TEST_ASSERT(holds(fs, "AAA", "LIST", "list"));
    ndfs_close(fs);
    return 0;
}

static int test_reading_without_a_type_still_finds_the_file(void)
{
    ndfs_filesystem_t *fs = new_floppy();
    uint8_t *data = NULL;
    size_t size = 0;
    TEST_ASSERT_NOT_NULL(fs);
    TEST_ASSERT_OK(put(fs, "SYSTEM/AAA:LIST", "list"));
    TEST_ASSERT_OK(ndfs_read_file(fs, "SYSTEM/AAA", &data, &size));
    TEST_ASSERT_EQUAL(4, size);
    ndfs_free_data(data);
    ndfs_close(fs);
    return 0;
}

static int test_rename_onto_a_name_in_use_is_refused(void)
{
    ndfs_filesystem_t *fs = new_floppy();
    TEST_ASSERT_NOT_NULL(fs);
    TEST_ASSERT_OK(put(fs, "SYSTEM/AAA:LIST", "list"));
    TEST_ASSERT_OK(put(fs, "SYSTEM/BBB:LIST", "other"));
    TEST_ASSERT_EQUAL(NDFS_ERR_ALREADY_EXISTS, ndfs_rename(fs, "SYSTEM/BBB:LIST", "SYSTEM/aaa:list"));
    TEST_ASSERT(holds(fs, "AAA", "LIST", "list"));
    TEST_ASSERT(holds(fs, "BBB", "LIST", "other"));

    /* A name is cut at 16 characters, so the name that is stored is the one that counts. */
    TEST_ASSERT_OK(put(fs, "SYSTEM/ABCDEFGHIJKLMNOP:LIST", "long"));
    TEST_ASSERT_EQUAL(NDFS_ERR_ALREADY_EXISTS,
                      ndfs_rename(fs, "SYSTEM/BBB:LIST", "SYSTEM/ABCDEFGHIJKLMNOPQ:LIST"));
    TEST_ASSERT_EQUAL(3, file_count(fs));
    ndfs_close(fs);
    return 0;
}

static int test_rename_to_a_free_name_type_or_itself_is_done(void)
{
    ndfs_filesystem_t *fs = new_floppy();
    TEST_ASSERT_NOT_NULL(fs);
    TEST_ASSERT_OK(put(fs, "SYSTEM/AAA:LIST", "list"));
    TEST_ASSERT_OK(put(fs, "SYSTEM/BBB:LIST", "other"));
    TEST_ASSERT_OK(ndfs_rename(fs, "SYSTEM/BBB:LIST", "SYSTEM/BBB:LIST"));
    TEST_ASSERT_OK(ndfs_rename(fs, "SYSTEM/BBB:LIST", "SYSTEM/AAA:MODE"));
    TEST_ASSERT_OK(ndfs_rename(fs, "SYSTEM/AAA:MODE", "SYSTEM/AAA"));
    TEST_ASSERT(holds(fs, "AAA", "LIST", "list"));
    TEST_ASSERT(holds(fs, "AAA", "", "other"));
    ndfs_close(fs);
    return 0;
}

void run_same_name_different_type_tests(void);

void run_same_name_different_type_tests(void)
{
    TEST_SUITE_BEGIN("Same name, different type");
    RUN_TEST(test_overwriting_one_type_leaves_the_others_alone);
    RUN_TEST(test_delete_respects_the_type);
    RUN_TEST(test_contiguous_file_does_not_collide_with_another_type);
    RUN_TEST(test_a_name_without_a_type_is_a_file_of_its_own);
    RUN_TEST(test_reading_without_a_type_still_finds_the_file);
    RUN_TEST(test_rename_onto_a_name_in_use_is_refused);
    RUN_TEST(test_rename_to_a_free_name_type_or_itself_is_done);
}
