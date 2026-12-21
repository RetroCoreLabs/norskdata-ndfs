/**
 * Tests for tools/ndtool/image_file.c: when ndtool writes the image file.
 *
 * Outside the shell a changing command writes the file at once. Inside the
 * shell it must change only the in-memory copy, so `quit` without `save`
 * leaves the file as it was (the ndtool README's promise). Measured broken
 * before 2026-11-04: shell `chmod`, then `quit` answered "no", changed the
 * file.
 *
 * SPDX-License-Identifier: MIT
 */

#include "test_framework.h"
#include "ndtool.h"
#include <ndfs/ndfs.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define IMAGE_FILE_TMP "test_ndtool_image_file_tmp.ndfs"

/* SYSTEM is made holding the pack's pages (all of a floppy's, half of a hard disk's), and
 * GIVE-USER-SPACE refuses more than the unreserved pool (54B, also when a write raises a
 * reservation). Tests that give other users pages first take SYSTEM's unused pages back
 * (TAKE-USER-SPACE). */
static ndfs_error_t give_back_system_quota(ndfs_filesystem_t *fs)
{
    ndfs_user_entry_t ue;
    ndfs_error_t err = ndfs_get_user(fs, 0, &ue);
    if (err != NDFS_OK)
        return err;
    return ndfs_update_user_quota(fs, 0, ue.pages_used);
}

static ndfs_filesystem_t *make_image(void)
{
    ndfs_filesystem_t *fs = NULL;
    ndfs_image_options_t opts;

    ndfs_image_options_init(&opts);
    opts.template_type = NDFS_TMPL_FLOPPY_360KB;
    strncpy(opts.directory_name, "SAVE", NDFS_NAME_MAX);
    opts.directory_name[NDFS_NAME_MAX] = '\0';
    if (ndfs_create_image(&fs, &opts) != NDFS_OK) return NULL;
    return fs;
}

/* True if the file on disk holds a user called NAME. */
static bool file_has_user(const char *name)
{
    size_t size = 0;
    uint8_t *data = ndtool_read_local_file(IMAGE_FILE_TMP, &size);
    ndfs_filesystem_t *fs = NULL;
    ndfs_user_entry_t *users = NULL;
    size_t count = 0, i;
    bool found = false;

    if (!data) return false;
    if (ndfs_open_buffer_copy(data, size, true, &fs) == NDFS_OK) {
        if (ndfs_get_users(fs, &users, &count) == NDFS_OK) {
            for (i = 0; i < count; i++) {
                if (strcmp(users[i].user_name, name) == 0) found = true;
            }
            ndfs_free_users(users);
        }
        ndfs_close(fs);
    }
    free(data);
    return found;
}

/* Outside the shell: ndtool_save_image writes the file. */
static int test_save_writes_outside_shell(void)
{
    ndtool_ctx_t ctx;

    memset(&ctx, 0, sizeof(ctx));
    ctx.fs = make_image();
    TEST_ASSERT_NOT_NULL(ctx.fs);
    ctx.image_path = IMAGE_FILE_TMP;
    remove(IMAGE_FILE_TMP);

    TEST_ASSERT_OK(give_back_system_quota(ctx.fs));
    TEST_ASSERT_OK(ndfs_add_user(ctx.fs, "ALICE", 10));
    TEST_ASSERT_EQUAL(0, ndtool_save_image(&ctx));
    TEST_ASSERT(file_has_user("ALICE"));
    TEST_ASSERT(!ctx.shell_unsaved);

    ndfs_close(ctx.fs);
    remove(IMAGE_FILE_TMP);
    return 0;
}

/* Inside the shell: the same call leaves the file alone until save. */
static int test_shell_writes_only_on_save(void)
{
    ndtool_ctx_t ctx;

    memset(&ctx, 0, sizeof(ctx));
    ctx.fs = make_image();
    TEST_ASSERT_NOT_NULL(ctx.fs);
    ctx.image_path = IMAGE_FILE_TMP;
    remove(IMAGE_FILE_TMP);
    TEST_ASSERT_EQUAL(0, ndtool_write_image(&ctx));   /* the file before */

    ctx.in_shell = true;
    TEST_ASSERT_OK(give_back_system_quota(ctx.fs));
    TEST_ASSERT_OK(ndfs_add_user(ctx.fs, "ALICE", 10));
    TEST_ASSERT_EQUAL(0, ndtool_save_image(&ctx));    /* what a cmd_* calls */
    TEST_ASSERT(ctx.shell_unsaved);
    TEST_ASSERT(!file_has_user("ALICE"));             /* not written */

    TEST_ASSERT_EQUAL(0, ndtool_write_image(&ctx));   /* shell `save` */
    TEST_ASSERT(!ctx.shell_unsaved);
    TEST_ASSERT(file_has_user("ALICE"));

    ndfs_close(ctx.fs);
    remove(IMAGE_FILE_TMP);
    return 0;
}

/* -n: nothing is written, in or out of the shell. */
static int test_dry_run_writes_nothing(void)
{
    ndtool_ctx_t ctx;

    memset(&ctx, 0, sizeof(ctx));
    ctx.fs = make_image();
    TEST_ASSERT_NOT_NULL(ctx.fs);
    ctx.image_path = IMAGE_FILE_TMP;
    remove(IMAGE_FILE_TMP);
    TEST_ASSERT_EQUAL(0, ndtool_write_image(&ctx));

    ctx.dry_run = true;
    TEST_ASSERT_OK(give_back_system_quota(ctx.fs));
    TEST_ASSERT_OK(ndfs_add_user(ctx.fs, "ALICE", 10));
    TEST_ASSERT_EQUAL(0, ndtool_save_image(&ctx));
    TEST_ASSERT(!file_has_user("ALICE"));

    ndfs_close(ctx.fs);
    remove(IMAGE_FILE_TMP);
    return 0;
}

#define XAT_LOCAL_TMP "test_ndtool_xat_tmp.TEXT"

static int write_text(const char *path, const char *text)
{
    return ndtool_write_local_file(path, (const uint8_t *)text, strlen(text));
}

/* --put --xat: the three dates come from the .xat file; a date it does not have stays. */
static int test_apply_xat_dates(void)
{
    ndtool_ctx_t ctx;
    ndfs_xat_properties_t p;
    uint32_t created;

    memset(&ctx, 0, sizeof(ctx));
    ctx.fs = make_image();
    TEST_ASSERT_NOT_NULL(ctx.fs);
    TEST_ASSERT_OK(give_back_system_quota(ctx.fs));
    TEST_ASSERT_OK(ndfs_add_user(ctx.fs, "ALICE", 10));
    TEST_ASSERT_OK(ndfs_write_file(ctx.fs, "ALICE/A:TEXT", (const uint8_t *)"abc", 3));
    TEST_ASSERT_OK(ndfs_get_file_properties(ctx.fs, "ALICE/A:TEXT", &p));
    created = p.date_created;
    TEST_ASSERT(created != 0);

    /* no .xat file */
    remove(XAT_LOCAL_TMP ".xat");
    TEST_ASSERT_EQUAL(0, ndtool_apply_xat(&ctx, XAT_LOCAL_TMP, "ALICE/A:TEXT"));
    TEST_ASSERT_OK(ndfs_get_file_properties(ctx.fs, "ALICE/A:TEXT", &p));
    TEST_ASSERT_EQUAL_UINT(created, p.date_created);

    /* one date of three, beside keys the tool does not know */
    TEST_ASSERT_EQUAL(0, write_text(XAT_LOCAL_TMP ".xat",
        "{\n\t\"ndfs.host_created\":\t1796209893,\n\t\"other\": 1,\n"
        "\t\"ndfs.last_read_date\":\t3108412133\n}"));
    TEST_ASSERT_EQUAL(0, ndtool_apply_xat(&ctx, XAT_LOCAL_TMP, "ALICE/A:TEXT"));
    TEST_ASSERT_OK(ndfs_get_file_properties(ctx.fs, "ALICE/A:TEXT", &p));
    TEST_ASSERT_EQUAL_UINT(created, p.date_created);
    TEST_ASSERT_EQUAL_UINT(3108412133u, p.last_read_date);

    /* all three */
    TEST_ASSERT_EQUAL(0, write_text(XAT_LOCAL_TMP ".xat",
        "{ \"ndfs.date_created\": 3108412132, \"ndfs.last_read_date\": 3108412134,"
        " \"ndfs.last_write_date\": 3108412135 }"));
    TEST_ASSERT_EQUAL(0, ndtool_apply_xat(&ctx, XAT_LOCAL_TMP, "ALICE/A:TEXT"));
    TEST_ASSERT_OK(ndfs_get_file_properties(ctx.fs, "ALICE/A:TEXT", &p));
    TEST_ASSERT_EQUAL_UINT(3108412132u, p.date_created);
    TEST_ASSERT_EQUAL_UINT(3108412134u, p.last_read_date);
    TEST_ASSERT_EQUAL_UINT(3108412135u, p.last_write_date);

    TEST_ASSERT(ndtool_apply_xat(&ctx, XAT_LOCAL_TMP, "ALICE/NONE:TEXT") != 0);

    remove(XAT_LOCAL_TMP ".xat");
    ndfs_close(ctx.fs);
    return 0;
}

void run_ndtool_image_file_tests(void)
{
    TEST_SUITE_BEGIN("ndtool Image File Tests");

    RUN_TEST(test_save_writes_outside_shell);
    RUN_TEST(test_shell_writes_only_on_save);
    RUN_TEST(test_dry_run_writes_nothing);
    RUN_TEST(test_apply_xat_dates);
}
