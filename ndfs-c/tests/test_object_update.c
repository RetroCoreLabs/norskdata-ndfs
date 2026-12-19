/**
 * ndfs_update_object: the words of a file's object entry that a host may set
 * (access, file type flags, open count, the three dates), one field at a time,
 * kept in the image, and a refusal for a read-only image and a missing file.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 1985-2026 Ronny Hansen
 */

#include "test_framework.h"
#include <ndfs/ndfs.h>
#include <string.h>
#include <stdlib.h>

static ndfs_filesystem_t *new_image(void)
{
    ndfs_filesystem_t *fs = NULL;
    ndfs_image_options_t opts;

    ndfs_image_options_init(&opts);
    opts.template_type = NDFS_TMPL_SMD_75MB;
    strcpy(opts.directory_name, "OBJUPD");
    if (ndfs_create_image(&fs, &opts) != NDFS_OK) return NULL;
    return fs;
}

/* Every field set, then read back from a copy of the image made after the change. */
static int test_all_fields_kept(void)
{
    ndfs_filesystem_t *fs = new_image(), *fs2 = NULL;
    ndfs_object_update_t u;
    ndfs_object_entry_t e;
    uint8_t *img = NULL;
    size_t img_n = 0;
    TEST_ASSERT_NOT_NULL(fs);
    TEST_ASSERT_OK(ndfs_write_file(fs, "SYSTEM/U:DATA", (const uint8_t *)"abc", 3));

    memset(&u, 0, sizeof u);
    u.fields = NDFS_OBJ_ACCESS | NDFS_OBJ_FILE_TYPE_FLAGS | NDFS_OBJ_TOTAL_OPEN_COUNT |
               NDFS_OBJ_DATE_CREATED | NDFS_OBJ_LAST_READ | NDFS_OBJ_LAST_WRITE;
    u.access_bits = 0x1234;
    u.file_type_flags = 0x00A5;
    u.total_open_count = 7;
    u.date_created = 0x01020304u;
    u.last_read_date = 0x05060708u;
    u.last_write_date = 0x090A0B0Cu;
    TEST_ASSERT_OK(ndfs_update_object(fs, "SYSTEM/U:DATA", &u));

    TEST_ASSERT_OK(ndfs_to_buffer(fs, &img, &img_n));
    ndfs_close(fs);
    TEST_ASSERT_OK(ndfs_open_buffer_copy(img, img_n, true, &fs2));
    free(img);
    TEST_ASSERT_OK(ndfs_get_object_entry(fs2, "U:DATA", "SYSTEM", &e));
    TEST_ASSERT_EQUAL(e.access_bits, 0x1234);
    TEST_ASSERT_EQUAL(e.file_type_flags, 0x00A5);
    TEST_ASSERT_EQUAL(e.total_open_count, 7);
    TEST_ASSERT_EQUAL(e.date_created, 0x01020304u);
    TEST_ASSERT_EQUAL(e.last_read_date, 0x05060708u);
    TEST_ASSERT_EQUAL(e.last_write_date, 0x090A0B0Cu);
    TEST_ASSERT_EQUAL(e.bytes_in_file, 3u);
    ndfs_close(fs2);
    return 0;
}

/* Only the fields named change; a date of 0 is a value here (ndfs_set_file_dates skips it). */
static int test_only_named_fields(void)
{
    ndfs_filesystem_t *fs = new_image();
    ndfs_object_update_t u;
    ndfs_object_entry_t before, after;
    TEST_ASSERT_NOT_NULL(fs);
    TEST_ASSERT_OK(ndfs_write_file(fs, "SYSTEM/V:DATA", (const uint8_t *)"x", 1));
    TEST_ASSERT_OK(ndfs_set_file_dates(fs, "SYSTEM/V:DATA", 11u, 22u, 33u));
    TEST_ASSERT_OK(ndfs_get_object_entry(fs, "V:DATA", "SYSTEM", &before));

    memset(&u, 0, sizeof u);
    u.fields = NDFS_OBJ_LAST_READ | NDFS_OBJ_TOTAL_OPEN_COUNT;
    u.last_read_date = 0;
    u.total_open_count = 3;
    u.access_bits = 0x7FFF;       /* not named: must not be used */
    u.date_created = 99u;         /* not named */
    TEST_ASSERT_OK(ndfs_update_object(fs, "SYSTEM/V:DATA", &u));
    TEST_ASSERT_OK(ndfs_get_object_entry(fs, "V:DATA", "SYSTEM", &after));
    TEST_ASSERT_EQUAL(after.last_read_date, 0u);
    TEST_ASSERT_EQUAL(after.total_open_count, 3);
    TEST_ASSERT_EQUAL(after.access_bits, before.access_bits);
    TEST_ASSERT_EQUAL(after.date_created, 11u);
    TEST_ASSERT_EQUAL(after.last_write_date, 33u);
    TEST_ASSERT_EQUAL(after.file_type_flags, before.file_type_flags);
    ndfs_close(fs);
    return 0;
}

/* The access word has 15 bits; a field bit nobody defined is refused, as are a missing file and a read-only image. */
static int test_refusals(void)
{
    ndfs_filesystem_t *fs = new_image(), *ro = NULL;
    ndfs_object_update_t u;
    uint8_t *img = NULL;
    size_t img_n = 0;
    TEST_ASSERT_NOT_NULL(fs);
    TEST_ASSERT_OK(ndfs_write_file(fs, "SYSTEM/W:DATA", (const uint8_t *)"x", 1));
    memset(&u, 0, sizeof u);
    u.fields = NDFS_OBJ_ACCESS;
    u.access_bits = 0x8000;
    TEST_ASSERT_EQUAL(ndfs_update_object(fs, "SYSTEM/W:DATA", &u), NDFS_ERR_INVALID_ARG);
    u.fields = 0x8000u;
    TEST_ASSERT_EQUAL(ndfs_update_object(fs, "SYSTEM/W:DATA", &u), NDFS_ERR_INVALID_ARG);
    u.fields = NDFS_OBJ_TOTAL_OPEN_COUNT;
    TEST_ASSERT_EQUAL(ndfs_update_object(fs, "SYSTEM/NONE:DATA", &u), NDFS_ERR_NOT_FOUND);
    TEST_ASSERT_EQUAL(ndfs_update_object(fs, "SYSTEM/W:DATA", NULL), NDFS_ERR_NULL_PTR);

    TEST_ASSERT_OK(ndfs_to_buffer(fs, &img, &img_n));
    ndfs_close(fs);
    TEST_ASSERT_OK(ndfs_open_buffer_copy(img, img_n, true, &ro));
    free(img);
    TEST_ASSERT_EQUAL(ndfs_update_object(ro, "SYSTEM/W:DATA", &u), NDFS_ERR_READ_ONLY);
    ndfs_close(ro);
    return 0;
}


/* Row 57 (nd-lang docs/measurements/s3fs-vs-ndfs-c-2026-12-19.md): SINTRAN refuses to delete a file that is open.
 * DLOBJ (S3FS 064146B, DELETE-FILE's routine) reads the entry first and, when its current open count (entry word 22B,
 * bytes 36-37) is not 0, returns error 105B and changes nothing (064175B-064201B). The image here carries a count
 * of 1 the way SINTRAN leaves it on the disc; the delete must be refused and the file, its pages and the free count
 * must stay as they were. The text SINTRAN prints for 105B is NOT VALIDATED. */
static int test_delete_refuses_an_open_file(void)
{
    ndfs_filesystem_t *fs = new_image(), *fs2 = NULL;
    ndfs_object_update_t u;
    ndfs_object_entry_t e;
    uint8_t *img = NULL;
    size_t img_n = 0, k, hits = 0;
    uint32_t free_before = 0, free_after = 0;
    TEST_ASSERT_NOT_NULL(fs);
    TEST_ASSERT_OK(ndfs_write_file(fs, "SYSTEM/OPENED:DATA", (const uint8_t *)"abc", 3));

    /* Mark the entry with an unusual total open count (bytes 38-39) so it can be found in the image bytes. */
    memset(&u, 0, sizeof u);
    u.fields = NDFS_OBJ_TOTAL_OPEN_COUNT;
    u.total_open_count = 0x5A3C;
    TEST_ASSERT_OK(ndfs_update_object(fs, "SYSTEM/OPENED:DATA", &u));
    TEST_ASSERT_OK(ndfs_to_buffer(fs, &img, &img_n));
    ndfs_close(fs);
    for (k = 0; k + 64 <= img_n; k += 64) {
        if (img[k + 38] == 0x5A && img[k + 39] == 0x3C) {
            img[k + 36] = 0x00; img[k + 37] = 0x01;     /* current open count 1 */
            hits++;
        }
    }
    TEST_ASSERT_EQUAL(1, hits);
    TEST_ASSERT_OK(ndfs_open_buffer_copy(img, img_n, false, &fs2));
    free(img);
    TEST_ASSERT_OK(ndfs_get_object_entry(fs2, "OPENED:DATA", "SYSTEM", &e));
    TEST_ASSERT_EQUAL(1, e.current_open_count);

    TEST_ASSERT_OK(ndfs_get_free_pages(fs2, &free_before));
    TEST_ASSERT_EQUAL(NDFS_ERR_FILE_OPEN, ndfs_delete_file(fs2, "SYSTEM/OPENED:DATA"));
    TEST_ASSERT_OK(ndfs_get_free_pages(fs2, &free_after));
    TEST_ASSERT_EQUAL(free_before, free_after);
    TEST_ASSERT_OK(ndfs_get_object_entry(fs2, "OPENED:DATA", "SYSTEM", &e));
    TEST_ASSERT_EQUAL(3u, e.bytes_in_file);
    ndfs_close(fs2);
    return 0;
}

void run_object_update_tests(void)
{
    TEST_SUITE_BEGIN("Object entry update");
    RUN_TEST(test_all_fields_kept);
    RUN_TEST(test_only_named_fields);
    RUN_TEST(test_refusals);
    RUN_TEST(test_delete_refuses_an_open_file);
}
