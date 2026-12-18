/**
 * Open files: read at any byte (ndfs_file_open / ndfs_file_pread), checked
 * against ndfs_read_file of the same file, for an indexed file, a sub-indexed
 * one (more than 512 pages) and a contiguous one.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 1985-2026 Ronny Hansen
 */

#include "test_framework.h"
#include <ndfs/ndfs.h>
#include <string.h>
#include <stdlib.h>
#include <stdbool.h>

static ndfs_filesystem_t *new_image(void)
{
    ndfs_filesystem_t *fs = NULL;
    ndfs_image_options_t opts;

    ndfs_image_options_init(&opts);
    opts.template_type = NDFS_TMPL_SMD_75MB;
    strcpy(opts.directory_name, "OPENF");
    if (ndfs_create_image(&fs, &opts) != NDFS_OK) return NULL;
    return fs;
}

static uint8_t *pattern(size_t n)
{
    uint8_t *b = (uint8_t *)malloc(n ? n : 1);
    size_t i;
    if (!b) return NULL;
    for (i = 0; i < n; i++) b[i] = (uint8_t)((i * 7u + i / 2048u) & 0xFF);
    return b;
}

/* Reads [off, off+len) through the handle and compares it with the whole-file read. */
static int same_as_whole(ndfs_filesystem_t *fs, const char *path, uint64_t off, size_t len)
{
    uint8_t *whole = NULL, *part;
    size_t whole_n = 0, got = 0, want;
    ndfs_file_t *f = NULL;
    int ok;

    if (ndfs_read_file(fs, path, &whole, &whole_n) != NDFS_OK) return 0;
    if (ndfs_file_open(fs, path, &f) != NDFS_OK) { ndfs_free_data(whole); return 0; }
    part = (uint8_t *)calloc(len ? len : 1, 1);
    want = off >= whole_n ? 0 : (whole_n - off < len ? whole_n - (size_t)off : len);
    ok = part && ndfs_file_size(f) == whole_n &&
         ndfs_file_pread(f, off, part, len, &got) == NDFS_OK && got == want &&
         (want == 0 || memcmp(part, whole + off, want) == 0);
    free(part);
    ndfs_file_close(f);
    ndfs_free_data(whole);
    return ok;
}

static int test_indexed_any_byte(void)
{
    ndfs_filesystem_t *fs = new_image();
    uint8_t *data = pattern(5000);
    TEST_ASSERT_NOT_NULL(fs);
    TEST_ASSERT_OK(ndfs_write_file(fs, "SYSTEM/R:DATA", data, 5000));
    TEST_ASSERT(same_as_whole(fs, "SYSTEM/R:DATA", 0, 5000));
    TEST_ASSERT(same_as_whole(fs, "SYSTEM/R:DATA", 2040, 20));   /* across pages 0 and 1 */
    TEST_ASSERT(same_as_whole(fs, "SYSTEM/R:DATA", 4090, 100));  /* cut at the end */
    TEST_ASSERT(same_as_whole(fs, "SYSTEM/R:DATA", 5000, 10));   /* at the end: nothing */
    TEST_ASSERT(same_as_whole(fs, "SYSTEM/R:DATA", 9999, 10));   /* past it: nothing */
    free(data);
    ndfs_close(fs);
    return 0;
}

static int test_subindexed_any_byte(void)
{
    ndfs_filesystem_t *fs = new_image();
    const size_t n = 600u * 2048u + 77u; /* more than 512 pages */
    uint8_t *data = pattern(n);
    ndfs_object_entry_t e;
    TEST_ASSERT_NOT_NULL(fs);
    TEST_ASSERT_OK(ndfs_write_file(fs, "SYSTEM/BIG:DATA", data, n));
    TEST_ASSERT_OK(ndfs_get_object_entry(fs, "BIG:DATA", "SYSTEM", &e));
    TEST_ASSERT_EQUAL(NDFS_PTR_SUBINDEXED, e.file_pointer.type);
    TEST_ASSERT(same_as_whole(fs, "SYSTEM/BIG:DATA", 512u * 2048u - 3u, 10)); /* across the first index block */
    TEST_ASSERT(same_as_whole(fs, "SYSTEM/BIG:DATA", n - 50u, 100));
    free(data);
    ndfs_close(fs);
    return 0;
}

static int test_contiguous_any_byte(void)
{
    ndfs_filesystem_t *fs = new_image();
    ndfs_object_entry_t e;
    TEST_ASSERT_NOT_NULL(fs);
    TEST_ASSERT_OK(ndfs_create_contiguous_file(fs, "SYSTEM/C:DATA", 4));
    TEST_ASSERT_OK(ndfs_get_object_entry(fs, "C:DATA", "SYSTEM", &e));
    TEST_ASSERT_EQUAL(NDFS_PTR_CONTIGUOUS, e.file_pointer.type);
    TEST_ASSERT(same_as_whole(fs, "SYSTEM/C:DATA", 0, 9000));
    ndfs_close(fs);
    return 0;
}

static int test_missing_file(void)
{
    ndfs_filesystem_t *fs = new_image();
    ndfs_file_t *f = (ndfs_file_t *)1;
    TEST_ASSERT_NOT_NULL(fs);
    TEST_ASSERT_EQUAL(NDFS_ERR_NOT_FOUND, ndfs_file_open(fs, "SYSTEM/NONE:DATA", &f));
    TEST_ASSERT_NULL(f);
    ndfs_close(fs);
    return 0;
}

/* ── Writes at any byte ─────────────────────────────────────────── */

static int check_integrity(ndfs_filesystem_t *fs)
{
    bool ok = false;
    return ndfs_verify_integrity(fs, &ok) == NDFS_OK && ok;
}

/* In place: the pages are there, nothing is allocated. */
static int test_write_in_place(void)
{
    ndfs_filesystem_t *fs = new_image();
    uint8_t *data = pattern(5000), *back = NULL;
    const uint8_t patch[6] = {1, 2, 3, 4, 5, 6};
    size_t n = 0;
    uint32_t free_before = 0, free_after = 0;
    ndfs_file_t *f = NULL;
    TEST_ASSERT_NOT_NULL(fs);
    TEST_ASSERT_OK(ndfs_write_file(fs, "SYSTEM/W:DATA", data, 5000));
    TEST_ASSERT_OK(ndfs_get_free_pages(fs, &free_before));
    TEST_ASSERT_OK(ndfs_file_open(fs, "SYSTEM/W:DATA", &f));
    TEST_ASSERT_OK(ndfs_file_pwrite(f, 2045, patch, sizeof patch)); /* across pages 0 and 1 */
    ndfs_file_close(f);
    memcpy(data + 2045, patch, sizeof patch);
    TEST_ASSERT_OK(ndfs_read_file(fs, "SYSTEM/W:DATA", &back, &n));
    TEST_ASSERT_EQUAL_UINT(5000, n);
    TEST_ASSERT(memcmp(back, data, 5000) == 0);
    TEST_ASSERT_OK(ndfs_get_free_pages(fs, &free_after));
    TEST_ASSERT_EQUAL_UINT(free_before, free_after);
    TEST_ASSERT(check_integrity(fs));
    ndfs_free_data(back);
    free(data);
    ndfs_close(fs);
    return 0;
}

/* Growing: a write past the end gets a new page, charged to the owner; the gap reads as zeros. */
static int test_write_grows(void)
{
    ndfs_filesystem_t *fs = new_image();
    uint8_t *data = pattern(5000), *back = NULL, *want;
    uint8_t tail[3000];
    size_t n = 0, i;
    uint32_t free_before = 0, free_after = 0;
    ndfs_object_entry_t before, after;
    ndfs_file_t *f = NULL;
    TEST_ASSERT_NOT_NULL(fs);
    for (i = 0; i < sizeof tail; i++) tail[i] = (uint8_t)(0xA0 + i % 17);
    TEST_ASSERT_OK(ndfs_write_file(fs, "SYSTEM/G:DATA", data, 5000));   /* pages 0-2 */
    TEST_ASSERT_OK(ndfs_get_object_entry(fs, "G:DATA", "SYSTEM", &before));
    TEST_ASSERT_OK(ndfs_get_free_pages(fs, &free_before));
    TEST_ASSERT_OK(ndfs_file_open(fs, "SYSTEM/G:DATA", &f));
    TEST_ASSERT_OK(ndfs_file_pwrite(f, 6000, tail, sizeof tail));      /* pages 2-4: 3 and 4 new */
    TEST_ASSERT_EQUAL_UINT(9000, ndfs_file_size(f));
    ndfs_file_close(f);
    want = (uint8_t *)calloc(9000, 1);
    TEST_ASSERT_NOT_NULL(want);
    memcpy(want, data, 5000);
    memcpy(want + 6000, tail, sizeof tail);
    TEST_ASSERT_OK(ndfs_read_file(fs, "SYSTEM/G:DATA", &back, &n));
    TEST_ASSERT_EQUAL_UINT(9000, n);
    TEST_ASSERT(memcmp(back, want, 9000) == 0);
    TEST_ASSERT_OK(ndfs_get_free_pages(fs, &free_after));
    TEST_ASSERT_EQUAL_UINT(free_before - 2, free_after);
    TEST_ASSERT_OK(ndfs_get_object_entry(fs, "G:DATA", "SYSTEM", &after));
    TEST_ASSERT_EQUAL_UINT(before.pages_in_file + 2, after.pages_in_file);
    TEST_ASSERT(check_integrity(fs));
    ndfs_free_data(back);
    free(want);
    free(data);
    ndfs_close(fs);
    return 0;
}

/* An empty file owns no page; the first write gives it an index block and a data page. */
static int test_write_empty_file(void)
{
    ndfs_filesystem_t *fs = new_image();
    uint8_t *data = pattern(100), *back = NULL;
    size_t n = 0;
    uint32_t free_before = 0, free_after = 0;
    ndfs_object_entry_t e;
    ndfs_file_t *f = NULL;
    TEST_ASSERT_NOT_NULL(fs);
    TEST_ASSERT_OK(ndfs_write_file(fs, "SYSTEM/E:DATA", data, 0));
    TEST_ASSERT_OK(ndfs_get_free_pages(fs, &free_before));
    TEST_ASSERT_OK(ndfs_file_open(fs, "SYSTEM/E:DATA", &f));
    TEST_ASSERT_OK(ndfs_file_pwrite(f, 0, data, 100));
    ndfs_file_close(f);
    TEST_ASSERT_OK(ndfs_read_file(fs, "SYSTEM/E:DATA", &back, &n));
    TEST_ASSERT_EQUAL_UINT(100, n);
    TEST_ASSERT(memcmp(back, data, 100) == 0);
    TEST_ASSERT_OK(ndfs_get_free_pages(fs, &free_after));
    TEST_ASSERT_EQUAL_UINT(free_before - 2, free_after);
    TEST_ASSERT_OK(ndfs_get_object_entry(fs, "E:DATA", "SYSTEM", &e));
    TEST_ASSERT_EQUAL(NDFS_PTR_INDEXED, e.file_pointer.type);
    TEST_ASSERT_EQUAL_UINT(1, e.pages_in_file);
    TEST_ASSERT(check_integrity(fs));
    ndfs_free_data(back);
    free(data);
    ndfs_close(fs);
    return 0;
}

/* Refused, never approximated: a contiguous file past its run, an indexed file past page 511. */
static int test_write_refused(void)
{
    ndfs_filesystem_t *fs = new_image();
    uint8_t *data = pattern(2048);
    ndfs_file_t *f = NULL;
    TEST_ASSERT_NOT_NULL(fs);
    TEST_ASSERT_OK(ndfs_create_contiguous_file(fs, "SYSTEM/C:DATA", 2));
    TEST_ASSERT_OK(ndfs_file_open(fs, "SYSTEM/C:DATA", &f));
    TEST_ASSERT_OK(ndfs_file_pwrite(f, 100, data, 10));
    TEST_ASSERT_EQUAL_UINT(110, ndfs_file_size(f));
    TEST_ASSERT_EQUAL(NDFS_ERR_NO_SPACE, ndfs_file_pwrite(f, 2u * 2048u, data, 1));
    TEST_ASSERT_EQUAL(NDFS_ERR_NO_SPACE, ndfs_file_set_size(f, 2u * 2048u + 1u));
    ndfs_file_close(f);
    TEST_ASSERT_OK(ndfs_write_file(fs, "SYSTEM/I:DATA", data, 2048));
    TEST_ASSERT_OK(ndfs_file_open(fs, "SYSTEM/I:DATA", &f));
    TEST_ASSERT_EQUAL(NDFS_ERR_OUT_OF_RANGE, ndfs_file_pwrite(f, 512u * 2048u, data, 1));
    TEST_ASSERT_EQUAL_UINT(2048, ndfs_file_size(f));
    TEST_ASSERT_OK(ndfs_file_set_size(f, 1000));
    TEST_ASSERT_EQUAL_UINT(1000, ndfs_file_size(f));
    ndfs_file_close(f);
    TEST_ASSERT(check_integrity(fs));
    free(data);
    ndfs_close(fs);
    return 0;
}

void run_open_file_tests(void)
{
    TEST_SUITE_BEGIN("Open files");
    RUN_TEST(test_indexed_any_byte);
    RUN_TEST(test_subindexed_any_byte);
    RUN_TEST(test_contiguous_any_byte);
    RUN_TEST(test_missing_file);
    RUN_TEST(test_write_in_place);
    RUN_TEST(test_write_grows);
    RUN_TEST(test_write_empty_file);
    RUN_TEST(test_write_refused);
}
