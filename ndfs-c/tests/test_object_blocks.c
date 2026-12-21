/**
 * Object blocks: more than 256 files in one user area, and the API that grants them.
 *
 * A SINTRAN user area holds 256 files per OBJECT BLOCK, one by default and up to
 * 16 (4096 files) on version K. Every implementation in this repository assumed
 * 256 was a hard limit until 2026-08-01; these tests cover the structure that
 * assumption hid, and the @GIVE-OBJECT-BLOCKS equivalent that raises the ceiling.
 *
 * Ground truth was measured on a live SINTRAN III K pack - see
 * docs/NDFS-OBJECT-BLOCKS-SPEC.md.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 1985-2026 Ronny Hansen
 * RetroCore Labs - https://github.com/RetroCoreLabs
 */

#include "test_framework.h"
#include <ndfs/filesystem.h>
#include <ndfs/image_creator.h>
#include <ndfs/object_entry.h>
#include <ndfs/user_entry.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- Helpers ---- */

/* A pack big enough to hold well past 256 one-page files. */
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

static ndfs_filesystem_t *create_pack(const char *name, uint32_t pages)
{
    ndfs_filesystem_t *fs = NULL;
    ndfs_image_options_t opts;

    ndfs_image_options_init(&opts);
    opts.template_type = NDFS_TMPL_CUSTOM;
    opts.custom_pages = pages;
    strncpy(opts.directory_name, name, NDFS_NAME_MAX);
    opts.directory_name[NDFS_NAME_MAX] = '\0';

    if (ndfs_create_image(&fs, &opts) != NDFS_OK) return NULL;
    return fs;
}

/* Write one tiny file called Fnnnn:DATA into SYSTEM. */
static ndfs_error_t put_file(ndfs_filesystem_t *fs, int n)
{
    char path[64];
    uint8_t byte = 0x41;
    snprintf(path, sizeof(path), "SYSTEM/F%04d:DATA", n);
    return ndfs_write_file(fs, path, &byte, 1);
}

/* ---- Byte 47: MXOBL / ACOBL ---- */

static int test_default_user_has_one_block(void)
{
    /* A fresh user gets one object block, which is what SINTRAN does. */
    ndfs_user_entry_t ue;
    ndfs_ue_init(&ue);
    TEST_ASSERT_EQUAL(1, ue.max_object_blocks);
    TEST_ASSERT_EQUAL(1, ue.allocated_object_blocks);
    return 0;
}

static int test_byte47_roundtrip(void)
{
    /* 0x31 is the value read off user BIGMAN on the live pack: MXOBL 4 (matching
     * its reported MAXIMUM NUMBER OF FILES of 1024) and ACOBL 2 (matching the
     * 482 files it held). A default user stores 0x00, which is why the byte
     * looked unused on every pack examined before this work. */
    static const struct { uint8_t raw; int max; int alloc; } cases[] = {
        { 0x00,  1,  1 },   /* default user: 256 files            */
        { 0x31,  4,  2 },   /* BIGMAN on the verified pack        */
        { 0xFF, 16, 16 },   /* the SINTRAN K ceiling: 4096 files  */
        { 0x10,  2,  1 },   /* granted a second block, unused yet */
    };
    size_t i;

    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        ndfs_user_entry_t ue;
        uint8_t buf[NDFS_ENTRY_SIZE];
        uint8_t out[NDFS_ENTRY_SIZE];

        memset(buf, 0, sizeof(buf));
        buf[0] = NDFS_USER_ENTRY_FLAG;
        buf[47] = cases[i].raw;

        TEST_ASSERT_OK(ndfs_ue_from_bytes(buf, NDFS_ENTRY_SIZE, 0, &ue));
        TEST_ASSERT_EQUAL(cases[i].max, ue.max_object_blocks);
        TEST_ASSERT_EQUAL(cases[i].alloc, ue.allocated_object_blocks);

        ndfs_ue_to_bytes(&ue, out);
        TEST_ASSERT_EQUAL(cases[i].raw, out[47]);
    }
    return 0;
}

/* ---- The file number is not the physical position ---- */

static int test_file_number_vector(void)
{
    /* Measured rule (nd-lang OBGK1 on SINTRAN K, OBG13 on L): block b of user
     * u is object-file pages b*2048 + u*8 .. +7, and the file number is
     * b*256 + the entry's place inside those 8 pages. */
    TEST_ASSERT_EQUAL(0, ndfs_oe_compute_file_number(0, 0));
    TEST_ASSERT_EQUAL(254, ndfs_oe_compute_file_number(7 * 32 + 30, 0));
    TEST_ASSERT_EQUAL(256, ndfs_oe_compute_file_number(2048 * 32, 0));
    TEST_ASSERT_EQUAL(275, ndfs_oe_compute_file_number(2112 * 32 + 19, 8));

    /* Inside a user's FIRST block the number IS the offset. */
    TEST_ASSERT_EQUAL(0, ndfs_oe_compute_file_number(8 * 32, 1));

    /* Edges: the highest user and the highest block (16 blocks, 0..15). */
    TEST_ASSERT_EQUAL(0, ndfs_oe_compute_file_number(2040 * 32, 255));
    TEST_ASSERT_EQUAL(4095,  /* the last file of the last block */
        ndfs_oe_compute_file_number((15u * 2048u + 2040u + 7u) * 32u + 31u, 255));
    /* Page 512 is user 64's first block under the measured rule. */
    TEST_ASSERT_EQUAL(0, ndfs_oe_compute_file_number(64 * 8 * 32, 64));

    /* A position outside any of that user's blocks must report -1 rather than a
     * plausible wrong answer. */
    TEST_ASSERT(ndfs_oe_compute_file_number(8 * 32, 2) < 0);

    /* F0500 at 18483 for user 8 is page 577: block 1 of user 8 under the OLD
     * ndfs (K-record) rule, which SINTRAN K does not see (nd-lang OBGK2).
     * Under the measured rule it belongs to no block of user 8. */
    TEST_ASSERT(ndfs_oe_compute_file_number(18483, 8) < 0);
    /* The real position, read 2026-12-20 off BIGDISK0-K-100.IMG: BIGMAN's F0500, which SINTRAN K lists as FILE 307,
     * is entry 67635 = page 2113 (block 1 of user 8 at 2048 + 8*8), slot 19. The 18483 above was a wrong record. */
    TEST_ASSERT_EQUAL(307, ndfs_oe_compute_file_number(67635, 8));
    TEST_ASSERT_EQUAL(190, ndfs_oe_compute_file_number(2238, 8));
    return 0;
}

/* ---- Granting: the @GIVE-OBJECT-BLOCKS equivalent ---- */

static int test_give_adds_to_the_maximum(void)
{
    /* Matches the live measurement: BIGMAN reported MAXIMUM NUMBER OF FILES 256,
     * and @GIVE-OBJECT-BLOCKS BIGMAN,3 took it to 1024. The command ADDS. */
    ndfs_filesystem_t *fs = create_pack("GIVE", 4000);
    ndfs_object_block_info_t info;
    uint8_t new_max = 0;

    TEST_ASSERT_NOT_NULL(fs);
    TEST_ASSERT_OK(ndfs_give_object_blocks(fs, "SYSTEM", 3, &new_max));
    TEST_ASSERT_EQUAL(4, new_max);

    TEST_ASSERT_OK(ndfs_get_object_block_info(fs, "SYSTEM", &info));
    TEST_ASSERT_EQUAL(4, info.max_object_blocks);
    TEST_ASSERT_EQUAL(1024, info.max_files);
    /* Granting must not pre-allocate: blocks come on demand, as SINTRAN does. */
    TEST_ASSERT_EQUAL(1, info.allocated_object_blocks);
    TEST_ASSERT_EQUAL(12, info.grantable_blocks);

    ndfs_close(fs);
    return 0;
}

static int test_give_refuses_past_sixteen(void)
{
    ndfs_filesystem_t *fs = create_pack("CEIL", 4000);
    ndfs_object_block_info_t info;

    TEST_ASSERT_NOT_NULL(fs);
    TEST_ASSERT_OK(ndfs_give_object_blocks(fs, "SYSTEM", 15, NULL));

    /* 16 blocks = 4096 files is the version-K ceiling. */
    TEST_ASSERT_EQUAL(NDFS_ERR_OUT_OF_RANGE,
                      ndfs_give_object_blocks(fs, "SYSTEM", 1, NULL));

    TEST_ASSERT_OK(ndfs_get_object_block_info(fs, "SYSTEM", &info));
    TEST_ASSERT_EQUAL(NDFS_MAX_OBJECT_BLOCKS, info.max_object_blocks);
    TEST_ASSERT_EQUAL(0, info.grantable_blocks);

    ndfs_close(fs);
    return 0;
}

static int test_give_rejects_an_overshoot_rather_than_clamping(void)
{
    /* Clamping would leave the caller believing it received what it asked for,
     * and the shortfall would surface later as a premature "user is full". */
    ndfs_filesystem_t *fs = create_pack("OVER", 4000);
    ndfs_object_block_info_t info;

    TEST_ASSERT_NOT_NULL(fs);
    TEST_ASSERT_EQUAL(NDFS_ERR_OUT_OF_RANGE,
                      ndfs_give_object_blocks(fs, "SYSTEM", 20, NULL));

    TEST_ASSERT_OK(ndfs_get_object_block_info(fs, "SYSTEM", &info));
    TEST_ASSERT_EQUAL(1, info.max_object_blocks);   /* unchanged */

    ndfs_close(fs);
    return 0;
}

static int test_give_validates_its_arguments(void)
{
    ndfs_filesystem_t *fs = create_pack("ARGS", 4000);

    TEST_ASSERT_NOT_NULL(fs);
    TEST_ASSERT_EQUAL(NDFS_ERR_INVALID_ARG,
                      ndfs_give_object_blocks(fs, "SYSTEM", 0, NULL));
    TEST_ASSERT_EQUAL(NDFS_ERR_NOT_FOUND,
                      ndfs_give_object_blocks(fs, "NOSUCHUSER", 1, NULL));

    ndfs_close(fs);
    return 0;
}

static int test_take_refuses_to_orphan_files(void)
{
    /* The maximum may never fall below the blocks actually allocated: a file's
     * number is derived from the block it sits in, so removing one would orphan
     * every file in it. */
    ndfs_filesystem_t *fs = create_pack("TAKE", 6000);
    ndfs_object_block_info_t info;
    uint8_t new_max = 0;
    int i;

    TEST_ASSERT_NOT_NULL(fs);
    TEST_ASSERT_OK(ndfs_give_object_blocks(fs, "SYSTEM", 3, NULL));

    /* Force a second block into use. */
    for (i = 0; i < NDFS_FILES_PER_OBJECT_BLOCK + 1; i++) {
        TEST_ASSERT_OK(put_file(fs, i));
    }
    TEST_ASSERT_OK(ndfs_get_object_block_info(fs, "SYSTEM", &info));
    TEST_ASSERT_EQUAL(2, info.allocated_object_blocks);

    /* Dropping the maximum to 1 would strand the files in block 1: refused with "user has files", as SINTRAN does
     * (TAOBL error 052B, S3FS 145064B-145153B; lane 2 OBG6 printed USER HAS FILES), not "out of range". */
    TEST_ASSERT_EQUAL(NDFS_ERR_HAS_FILES,
                      ndfs_take_object_blocks(fs, "SYSTEM", 3, NULL));

    /* Down to the allocated count is fine. */
    TEST_ASSERT_OK(ndfs_take_object_blocks(fs, "SYSTEM", 2, &new_max));
    TEST_ASSERT_EQUAL(2, new_max);

    ndfs_close(fs);
    return 0;
}

/* ---- Creating past 256 files ---- */

static int test_creating_file_257_allocates_a_second_block(void)
{
    ndfs_filesystem_t *fs = create_pack("GROW", 6000);
    ndfs_object_block_info_t info;
    int i;

    TEST_ASSERT_NOT_NULL(fs);
    TEST_ASSERT_OK(ndfs_give_object_blocks(fs, "SYSTEM", 3, NULL));

    for (i = 0; i < NDFS_FILES_PER_OBJECT_BLOCK; i++) {
        TEST_ASSERT_OK(put_file(fs, i));
    }
    TEST_ASSERT_OK(ndfs_get_object_block_info(fs, "SYSTEM", &info));
    TEST_ASSERT_EQUAL(1, info.allocated_object_blocks);

    /* This is the write that used to fail with "object table is full". */
    TEST_ASSERT_OK(put_file(fs, NDFS_FILES_PER_OBJECT_BLOCK));

    TEST_ASSERT_OK(ndfs_get_object_block_info(fs, "SYSTEM", &info));
    TEST_ASSERT_EQUAL(2, info.allocated_object_blocks);
    TEST_ASSERT_EQUAL(NDFS_FILES_PER_OBJECT_BLOCK + 1, info.files_in_use);

    ndfs_close(fs);
    return 0;
}

static int test_soft_limit_is_distinguishable_from_the_hard_one(void)
{
    /* With one block the limit is 256 - and now the error says which kind of
     * limit that is, so a copy loop can tell the operator what to do. */
    ndfs_filesystem_t *fs = create_pack("LIMIT", 6000);
    int i;

    TEST_ASSERT_NOT_NULL(fs);

    for (i = 0; i < NDFS_FILES_PER_OBJECT_BLOCK; i++) {
        TEST_ASSERT_OK(put_file(fs, i));
    }

    /* MXOBL is 1, well below 16, so this is grantable - not the hard ceiling. */
    TEST_ASSERT_EQUAL(NDFS_ERR_OBJ_BLOCKS_FULL,
                      put_file(fs, NDFS_FILES_PER_OBJECT_BLOCK));

    /* Granting a block makes the very same write succeed. */
    TEST_ASSERT_OK(ndfs_give_object_blocks(fs, "SYSTEM", 1, NULL));
    TEST_ASSERT_OK(put_file(fs, NDFS_FILES_PER_OBJECT_BLOCK));

    ndfs_close(fs);
    return 0;
}

static int test_file_numbers_are_contiguous_across_the_boundary(void)
{
    /* 260 files must be numbered 0..259 with no duplicates and no gaps, even
     * though the physical positions jump a whole index block at 256. */
    ndfs_filesystem_t *fs = create_pack("NUMS", 6000);
    ndfs_object_entry_t *objs = NULL;
    size_t count = 0, i;
    const int total = NDFS_FILES_PER_OBJECT_BLOCK + 4;
    unsigned char seen[NDFS_FILES_PER_OBJECT_BLOCK + 4];
    int owned = 0;

    TEST_ASSERT_NOT_NULL(fs);
    TEST_ASSERT_OK(ndfs_give_object_blocks(fs, "SYSTEM", 3, NULL));

    for (i = 0; i < (size_t)total; i++) {
        TEST_ASSERT_OK(put_file(fs, (int)i));
    }

    memset(seen, 0, sizeof(seen));
    TEST_ASSERT_OK(ndfs_get_object_entries(fs, &objs, &count));
    TEST_ASSERT_NOT_NULL(objs);

    for (i = 0; i < count; i++) {
        if (objs[i].user_index != 0) continue;       /* SYSTEM is index 0 */
        owned++;
        TEST_ASSERT((int32_t)objs[i].file_number >= 0);
        TEST_ASSERT((int)objs[i].file_number < total);
        TEST_ASSERT_EQUAL(0, seen[objs[i].file_number]);   /* no duplicates */
        seen[objs[i].file_number] = 1;
    }
    ndfs_free_object_entries(objs);

    TEST_ASSERT_EQUAL(total, owned);
    for (i = 0; i < (size_t)total; i++) {
        TEST_ASSERT_EQUAL(1, seen[i]);                     /* no gaps */
    }

    ndfs_close(fs);
    return 0;
}

/* ---- Measured on SINTRAN III L (lane 2, nd-lang docs/measurements/object-blocks-on-disc-2026-12-19.md) and read in
 * the S3FS carve (NDInsight tools/sintran-segment-carver/versions/L-VSX-500/re/file-system-s3fs, GIOBL/TAOBL, WINDX,
 * WOBJE; nd-lang docs/measurements/s3fs-vs-ndfs-c-2026-12-19.md rows 29 and 31). ---- */

/* SYSTEM's file F0256 is the first and only file of its block 1, on a pack given 3 more blocks. */
static ndfs_filesystem_t *pack_with_block_one_in_use(void)
{
    ndfs_filesystem_t *fs = create_pack("BLK1", 6000);
    int i;
    if (!fs) return NULL;
    if (ndfs_give_object_blocks(fs, "SYSTEM", 3, NULL) != NDFS_OK) { ndfs_close(fs); return NULL; }
    for (i = 0; i <= NDFS_FILES_PER_OBJECT_BLOCK; i++) {
        if (put_file(fs, i) != NDFS_OK) { ndfs_close(fs); return NULL; }
    }
    return fs;
}

static uint32_t system_pages_used(const ndfs_filesystem_t *fs)
{
    ndfs_user_entry_t ue;
    if (ndfs_get_user(fs, 0, &ue) != NDFS_OK) return 0xFFFFFFFFu;
    return ue.pages_used;
}

static int test_subindex_links_index_pages_as_indexed(void)
{
    /* Row 31: an index page linked into the object file's sub-index page has an INDEXED pointer (bit 14 of its
     * first word, 040000B), as WINDX writes it (BSET ONE 160 at 052725B) and as the disc shows (OBG7: sub-index
     * page 43245B, double word 4 = 040000 043244). */
    ndfs_filesystem_t *fs = pack_with_block_one_in_use();
    const ndfs_master_block_t *mb = NULL;
    uint8_t page[NDFS_PAGE_SIZE];
    int k, linked = 0;

    TEST_ASSERT_NOT_NULL(fs);
    TEST_ASSERT_OK(ndfs_get_master_block(fs, &mb));
    TEST_ASSERT_EQUAL(NDFS_PTR_SUBINDEXED, mb->object_file_ptr.type);
    TEST_ASSERT_OK(ndfs_read_disk_page(fs, mb->object_file_ptr.block_id, page));
    for (k = 0; k < 512; k++) {
        ndfs_block_pointer_t q = ndfs_bp_from_bytes(page, (size_t)k * 4);
        if (!ndfs_bp_is_valid(&q)) continue;
        linked++;
        TEST_ASSERT_EQUAL(NDFS_PTR_INDEXED, q.type);
        TEST_ASSERT_EQUAL(0x40, page[k * 4]);          /* 040000B in the first word */
    }
    TEST_ASSERT(linked >= 2);                          /* the old index page and the new one */
    ndfs_close(fs);
    return 0;
}

static int test_delete_of_the_last_entry_gives_its_object_page_back(void)
{
    /* Row 27: a new object-file page is charged to the user whose entry it holds (WOBJE 056033B, CUSED +1); lane 2
     * OBG7: F162, the first file of SYSTEM's block 1, took three pages (object page, index page, sub-index page) and
     * SYSTEM's pages in use went 17097 -> 17098, so only the object page is charged.
     * Row 29: when the last entry of an object-file page is cleared, the page goes back to the free map and is no
     * longer charged (WOBJE 056215B-056250B; lane 2 OBG7 -> OBG9: page 43246B freed, 17098 -> 17097).
     * c = what one file of this size costs, from deleting F0010 in block 0, whose object page keeps other entries. */
    ndfs_filesystem_t *fs = create_pack("BLK1", 6000);
    uint32_t fA = 0, fB = 0, fC = 0, fD = 0, uA, uB, uC, uD, c;
    int i;

    TEST_ASSERT_NOT_NULL(fs);
    TEST_ASSERT_OK(ndfs_give_object_blocks(fs, "SYSTEM", 3, NULL));
    for (i = 0; i < NDFS_FILES_PER_OBJECT_BLOCK; i++) TEST_ASSERT_OK(put_file(fs, i));
    TEST_ASSERT_OK(ndfs_get_free_pages(fs, &fA)); uA = system_pages_used(fs);
    TEST_ASSERT_OK(put_file(fs, NDFS_FILES_PER_OBJECT_BLOCK));            /* F0256, block 1 */
    TEST_ASSERT_OK(ndfs_get_free_pages(fs, &fB)); uB = system_pages_used(fs);
    TEST_ASSERT_OK(ndfs_delete_file(fs, "SYSTEM/F0010:DATA"));
    TEST_ASSERT_OK(ndfs_get_free_pages(fs, &fC)); uC = system_pages_used(fs);
    c = fC - fB;
    TEST_ASSERT(c >= 1);
    TEST_ASSERT_EQUAL(uB - c, uC);
    (void)fA;

    TEST_ASSERT_EQUAL(uA + c + 1, uB);                                    /* row 27 */

    TEST_ASSERT_OK(ndfs_delete_file(fs, "SYSTEM/F0256:DATA"));
    TEST_ASSERT_OK(ndfs_get_free_pages(fs, &fD)); uD = system_pages_used(fs);
    TEST_ASSERT_EQUAL(fC + c + 1, fD);                                    /* row 29 */
    TEST_ASSERT_EQUAL(uC - (c + 1), uD);
    ndfs_close(fs);
    return 0;
}

static int test_take_drops_empty_blocks_and_refuses_used_ones(void)
{
    /* GIOBL/TAOBL: TAKE lowers the maximum; while the allocated count is above it, the top allocated block must be
     * empty (else 052B, which SINTRAN prints as USER HAS FILES, and nothing is written) and the allocated count drops
     * with it. Lane 2 OBG6: TAKE SYSTEM,1 with F162 in block 1 printed USER HAS FILES; after DELETE-FILE F162 the
     * same TAKE left user entry word 27B at 0 (maximum 1, allocated 1). */
    ndfs_filesystem_t *fs = pack_with_block_one_in_use();
    ndfs_object_block_info_t info;
    uint8_t new_max = 0;

    TEST_ASSERT_NOT_NULL(fs);
    TEST_ASSERT_EQUAL(NDFS_ERR_HAS_FILES, ndfs_take_object_blocks(fs, "SYSTEM", 3, NULL));
    TEST_ASSERT_OK(ndfs_get_object_block_info(fs, "SYSTEM", &info));
    TEST_ASSERT_EQUAL(4, info.max_object_blocks);       /* nothing written */
    TEST_ASSERT_EQUAL(2, info.allocated_object_blocks);

    TEST_ASSERT_OK(ndfs_delete_file(fs, "SYSTEM/F0256:DATA"));
    TEST_ASSERT_OK(ndfs_take_object_blocks(fs, "SYSTEM", 3, &new_max));
    TEST_ASSERT_EQUAL(1, new_max);
    TEST_ASSERT_OK(ndfs_get_object_block_info(fs, "SYSTEM", &info));
    TEST_ASSERT_EQUAL(1, info.max_object_blocks);
    TEST_ASSERT_EQUAL(1, info.allocated_object_blocks);

    /* Below one block: refused (TAOBL error 174B, ILLEGAL PARAMETER on lane 2 OBG5). */
    TEST_ASSERT_EQUAL(NDFS_ERR_OUT_OF_RANGE, ndfs_take_object_blocks(fs, "SYSTEM", 1, NULL));
    ndfs_close(fs);
    return 0;
}

static int test_take_refuses_a_full_block_above_an_empty_one(void)
{
    /* Files in blocks 0 and 2, block 1 emptied. TAOBL lowers the allocated count from the top, so going down to 2
     * blocks reaches block 2 first, which holds F0512: 052B (USER HAS FILES), nothing written. Counting the index
     * groups in use (2, not above 2) allowed it until 2026-12-20. */
    ndfs_filesystem_t *fs = create_pack("TAKE2", 6000);
    ndfs_object_block_info_t info;
    int i;
    char path[32];
    TEST_ASSERT_NOT_NULL(fs);
    TEST_ASSERT_OK(ndfs_give_object_blocks(fs, "SYSTEM", 3, NULL));
    for (i = 0; i <= 2 * NDFS_FILES_PER_OBJECT_BLOCK; i++) TEST_ASSERT_OK(put_file(fs, i));
    for (i = NDFS_FILES_PER_OBJECT_BLOCK; i < 2 * NDFS_FILES_PER_OBJECT_BLOCK; i++) {
        (void)snprintf(path, sizeof path, "SYSTEM/F%04d:DATA", i);
        TEST_ASSERT_OK(ndfs_delete_file(fs, path));
    }
    TEST_ASSERT_EQUAL(NDFS_ERR_HAS_FILES, ndfs_take_object_blocks(fs, "SYSTEM", 2, NULL));
    TEST_ASSERT_OK(ndfs_get_object_block_info(fs, "SYSTEM", &info));
    TEST_ASSERT_EQUAL(4, info.max_object_blocks);
    TEST_ASSERT_EQUAL(3, info.allocated_object_blocks);
    ndfs_close(fs);
    return 0;
}

/* ---- Where object block b of user u lives: page b*2048 + u*8 of the object file ----
 * Measured on SINTRAN III VSX/500 L (lane 2 OBG7: block 1 of user 0 at page 2048, sub-index slot 4) and on
 * SINTRAN III VSX/500 K (lane 2 OBGK1 on nd100x BIGDISK0-K-100.IMG: the same, groups 1-3 left empty; the pack as
 * shipped has user 8's block 1 at page 2112); nd-lang docs/measurements/object-blocks-on-disc-2026-12-19.md
 * sections 5 and 5c, commit 8b9885d22; carve TAOBL 145101B-145110B, ROBJE 055607B-055611B. */

static uint32_t object_page_of(ndfs_filesystem_t *fs, const char *name, const char *user)
{
    ndfs_object_entry_t e;
    if (ndfs_get_object_entry(fs, name, user, &e) != NDFS_OK) return 0xFFFFFFFFu;
    return e.object_index / NDFS_ENTRIES_PER_PAGE;
}

static int test_block_one_is_at_page_b2048_plus_u8(void)
{
    ndfs_filesystem_t *fs = pack_with_block_one_in_use();       /* SYSTEM = user 0, F0256 first of block 1 */
    TEST_ASSERT_NOT_NULL(fs);
    TEST_ASSERT_EQUAL(0, object_page_of(fs, "F0000:DATA", "SYSTEM"));
    TEST_ASSERT_EQUAL(2048, object_page_of(fs, "F0256:DATA", "SYSTEM"));
    ndfs_close(fs);
    return 0;
}

static int test_user_eight_block_one_is_at_page_2112(void)
{
    ndfs_filesystem_t *fs = create_pack("U8", 20000);
    ndfs_user_entry_t ue;
    char path[64];
    int i;
    uint8_t byte = 0x41;

    TEST_ASSERT_NOT_NULL(fs);
    /* Users 1..8 after SYSTEM; the eighth gets index 8. */
    TEST_ASSERT_OK(give_back_system_quota(fs));
    for (i = 1; i <= 8; i++) {
        char name[16];
        snprintf(name, sizeof(name), "USR%d", i);
        TEST_ASSERT_OK(ndfs_add_user(fs, name, 2000));
    }
    TEST_ASSERT_OK(ndfs_get_user(fs, 8, &ue));
    TEST_ASSERT_EQUAL(0, strcmp(ue.user_name, "USR8"));
    TEST_ASSERT_OK(ndfs_give_object_blocks(fs, "USR8", 1, NULL));
    for (i = 0; i <= NDFS_FILES_PER_OBJECT_BLOCK; i++) {
        snprintf(path, sizeof(path), "USR8/G%04d:DATA", i);
        TEST_ASSERT_OK(ndfs_write_file(fs, path, &byte, 1));
    }
    TEST_ASSERT_EQUAL(64, object_page_of(fs, "G0000:DATA", "USR8"));
    TEST_ASSERT_EQUAL(2112, object_page_of(fs, "G0256:DATA", "USR8"));
    ndfs_close(fs);
    return 0;
}

static int test_k_record_placement_is_still_there_as_an_option(void)
{
    /* The older rule from docs/NDFS-OBJECT-BLOCKS-SPEC.md section 6.1 (a block past block 0 in the first free
     * higher group) is NOT what SINTRAN K or L does (OBGK1, nd-lang 8b9885d22); kept as an option, Ronny's decision
     * 2026-12-19. With it, block 1 of user 0 goes to group 1, page 512. */
    ndfs_filesystem_t *fs = create_pack("KREC", 6000);
    int i;
    TEST_ASSERT_NOT_NULL(fs);
    TEST_ASSERT_OK(ndfs_set_object_block_placement(fs, NDFS_PLACEMENT_K_RECORD));
    TEST_ASSERT_OK(ndfs_give_object_blocks(fs, "SYSTEM", 1, NULL));
    for (i = 0; i <= NDFS_FILES_PER_OBJECT_BLOCK; i++) TEST_ASSERT_OK(put_file(fs, i));
    TEST_ASSERT_EQUAL(512, object_page_of(fs, "F0256:DATA", "SYSTEM"));
    TEST_ASSERT_EQUAL(NDFS_ERR_INVALID_ARG, ndfs_set_object_block_placement(fs, (ndfs_block_placement_t)7));
    ndfs_close(fs);
    return 0;
}

static int test_block_one_entry_carries_its_block_in_word_16(void)
{
    /* Measured, lane 2 OBG7 (nd-lang docs/measurements/object-blocks-on-disc-2026-12-19.md): F161, file 255,
     * has word 16B = 0 and word 21B (bytes 34-35) = 377B; F162, file 256 and the first of block 1, has word 16B =
     * 010000B (block 1 in bits 15-12) and word 21B = 0. SINTRAN's create sets word 16B := block << 12
     * (s3fs-vs-ndfs-c-2026-12-19.md row 23).
     * CORRECTED 2026-12-20: Word 16B is octal: word 14 = bytes 28-29 (file_type_flags). Read raw 2026-12-20: on the
     * OBGK1 disc SINTRAN K made KF003 (file 254) with word 16B = 0 and KF004 (file 256, first of block 1) with
     * 010000B; on BIGDISK0-K-100 BIGMAN F0250 = 000020B and F0500 (FILE 307) = 010020B. Bytes 32-33 are 0 in all
     * four. Lane 2 OBG7 (L) gives the same 010000B for F162.
     * Until then this library wrote the block into byte 32 (word 20B). */
    ndfs_filesystem_t *fs = pack_with_block_one_in_use();
    ndfs_object_entry_t e;
    TEST_ASSERT_NOT_NULL(fs);
    TEST_ASSERT_OK(ndfs_get_object_entry(fs, "F0255:DATA", "SYSTEM", &e));
    TEST_ASSERT_EQUAL(0, e.file_type_flags >> 12);
    TEST_ASSERT_EQUAL(NDFS_FT_INDEXED, e.file_type_flags & 0x0FFFu);
    TEST_ASSERT_EQUAL(0, e.file_type);
    TEST_ASSERT_EQUAL(0xFF, e.disk_object_index & 0xFF);
    TEST_ASSERT_OK(ndfs_get_object_entry(fs, "F0256:DATA", "SYSTEM", &e));
    TEST_ASSERT_EQUAL(1, e.file_type_flags >> 12);
    TEST_ASSERT_EQUAL(NDFS_FT_INDEXED, e.file_type_flags & 0x0FFFu);
    TEST_ASSERT_EQUAL(0, e.file_type);
    TEST_ASSERT_EQUAL(0, e.disk_object_index & 0xFF);
    /* Writing the file again keeps the block in word 16B. */
    TEST_ASSERT_OK(ndfs_write_file(fs, "SYSTEM/F0256:DATA", (const uint8_t *)"AGAIN", 5));
    TEST_ASSERT_OK(ndfs_get_object_entry(fs, "F0256:DATA", "SYSTEM", &e));
    TEST_ASSERT_EQUAL(1, e.file_type_flags >> 12);
    TEST_ASSERT_EQUAL(NDFS_FT_INDEXED, e.file_type_flags & 0x0FFFu);
    ndfs_close(fs);
    return 0;
}

/* A disc where the OLD ndfs placement put F0256 (the first file of block 1 of SYSTEM) in index group 1, page 512,
 * as lane 2 OBGK2 prepared it. Returns the image bytes (free them) and leaves the pack closed. */
static const uint8_t OLD_WAY_DATA[] = "PLACED THE OLD WAY";
static uint8_t *old_way_image(size_t *out_n)
{
    ndfs_filesystem_t *fs = create_pack("OLDW", 6000);
    uint8_t *img = NULL;
    int i;
    if (!fs) return NULL;
    if (ndfs_set_object_block_placement(fs, NDFS_PLACEMENT_K_RECORD) != NDFS_OK
        || ndfs_give_object_blocks(fs, "SYSTEM", 1, NULL) != NDFS_OK) { ndfs_close(fs); return NULL; }
    for (i = 0; i < NDFS_FILES_PER_OBJECT_BLOCK; i++) {
        if (put_file(fs, i) != NDFS_OK) { ndfs_close(fs); return NULL; }
    }
    if (ndfs_write_file(fs, "SYSTEM/F0256:DATA", OLD_WAY_DATA, sizeof(OLD_WAY_DATA)) != NDFS_OK
        || object_page_of(fs, "F0256:DATA", "SYSTEM") != 512
        || ndfs_to_buffer(fs, &img, out_n) != NDFS_OK) { ndfs_close(fs); return NULL; }
    ndfs_close(fs);
    return img;
}

static int test_old_way_file_is_listed_read_and_marked(void)
{
    /* SINTRAN K does not see such a file (OBGK2: FILE-STATISTICS and LIST-FILES print nothing for it). The library
     * still lists and reads it, and marks it. Ronny's decision 2026-12-19 ("show + repair"). */
    size_t n = 0;
    uint8_t *img = old_way_image(&n);
    ndfs_filesystem_t *fs = NULL;
    ndfs_object_entry_t e;
    uint8_t *data = NULL;
    size_t size = 0;

    TEST_ASSERT_NOT_NULL(img);
    TEST_ASSERT_OK(ndfs_open_buffer_copy(img, n, true, &fs));
    free(img);
    TEST_ASSERT_OK(ndfs_get_object_entry(fs, "F0256:DATA", "SYSTEM", &e));
    TEST_ASSERT(e.sintran_cannot_see);
    TEST_ASSERT_EQUAL(256, (int)e.file_number);
    TEST_ASSERT_OK(ndfs_get_object_entry(fs, "F0000:DATA", "SYSTEM", &e));
    TEST_ASSERT(!e.sintran_cannot_see);
    TEST_ASSERT_OK(ndfs_read_file(fs, "SYSTEM/F0256:DATA", &data, &size));
    TEST_ASSERT_EQUAL((int)sizeof(OLD_WAY_DATA), (int)size);
    TEST_ASSERT(memcmp(data, OLD_WAY_DATA, size) == 0);
    ndfs_free_data(data);
    ndfs_close(fs);
    return 0;
}

static int test_fsck_moves_an_old_way_file_where_sintran_looks(void)
{
    size_t n = 0, n2 = 0;
    uint8_t *img = old_way_image(&n);
    uint8_t *img2 = NULL;
    ndfs_filesystem_t *fs = NULL, *fs2 = NULL;
    ndfs_fsck_options_t o;
    ndfs_fsck_result_t r;
    ndfs_object_entry_t e;
    uint8_t *data = NULL;
    size_t size = 0;

    TEST_ASSERT_NOT_NULL(img);
    TEST_ASSERT_OK(ndfs_open_buffer_copy(img, n, false, &fs));
    free(img);

    /* The plain check names it. */
    memset(&o, 0, sizeof(o));
    TEST_ASSERT_OK(ndfs_fsck_ex(fs, &o, &r));
    TEST_ASSERT(strstr(r.report, "SINTRAN cannot see") != NULL);
    ndfs_fsck_result_free(&r);

    /* The repair moves it to block 1 of user 0 the way SINTRAN places it: page 2048, entry 0. */
    o.fix = true;
    o.force = true;
    TEST_ASSERT_OK(ndfs_fsck_ex(fs, &o, &r));
    TEST_ASSERT(r.repairs >= 1);
    ndfs_fsck_result_free(&r);

    TEST_ASSERT_OK(ndfs_to_buffer(fs, &img2, &n2));
    ndfs_close(fs);
    TEST_ASSERT_OK(ndfs_open_buffer_copy(img2, n2, false, &fs2));
    free(img2);

    TEST_ASSERT_OK(ndfs_get_object_entry(fs2, "F0256:DATA", "SYSTEM", &e));
    TEST_ASSERT_EQUAL(2048u * 32u, e.object_index);
    TEST_ASSERT(!e.sintran_cannot_see);
    TEST_ASSERT_EQUAL(256, ndfs_oe_compute_file_number(e.object_index, 0));
    TEST_ASSERT_EQUAL(1, e.file_type_flags >> 12);
    TEST_ASSERT_OK(ndfs_read_file(fs2, "SYSTEM/F0256:DATA", &data, &size));
    TEST_ASSERT_EQUAL((int)sizeof(OLD_WAY_DATA), (int)size);
    TEST_ASSERT(memcmp(data, OLD_WAY_DATA, size) == 0);
    ndfs_free_data(data);

    /* Nothing left to move, and the image checks clean. */
    memset(&o, 0, sizeof(o));
    TEST_ASSERT_OK(ndfs_fsck_ex(fs2, &o, &r));
    TEST_ASSERT(strstr(r.report, "SINTRAN cannot see") == NULL);
    if (r.verdict != NDFS_FSCK_CLEAN) printf("\n%s\n", r.report);   /* say why, on failure */
    TEST_ASSERT_EQUAL(NDFS_FSCK_CLEAN, r.verdict);
    ndfs_fsck_result_free(&r);
    ndfs_close(fs2);
    return 0;
}

/* ---- Edge cases of the measured placement (Ronny, 2026-12-19) ---- */

static int test_highest_user_block_one_is_at_page_4088(void)
{
    /* User 255, block 1: 1*2048 + 255*8 = 4088 (index group 4*1 + 255/64 = 7, slot 63). */
    ndfs_filesystem_t *fs = create_pack("U255", 30000);
    ndfs_user_entry_t ue;
    char name[16], path[64];
    uint8_t byte = 0x41;
    int i;

    TEST_ASSERT_NOT_NULL(fs);
    TEST_ASSERT_OK(give_back_system_quota(fs));
    for (i = 1; i <= 255; i++) {
        snprintf(name, sizeof(name), "U%d", i);
        TEST_ASSERT_OK(ndfs_add_user(
            fs, name, i == 255 ? 600 : 0)); /* only U255 writes; 255 x 600 is more than the pack */
    }
    TEST_ASSERT_OK(ndfs_get_user(fs, 255, &ue));
    TEST_ASSERT_EQUAL(0, strcmp(ue.user_name, "U255"));
    TEST_ASSERT_OK(ndfs_give_object_blocks(fs, "U255", 1, NULL));
    for (i = 0; i <= NDFS_FILES_PER_OBJECT_BLOCK; i++) {
        snprintf(path, sizeof(path), "U255/H%04d:DATA", i);
        TEST_ASSERT_OK(ndfs_write_file(fs, path, &byte, 1));
    }
    TEST_ASSERT_EQUAL(2040, object_page_of(fs, "H0000:DATA", "U255"));
    TEST_ASSERT_EQUAL(4088, object_page_of(fs, "H0256:DATA", "U255"));
    ndfs_close(fs);
    return 0;
}

static int test_fsck_counts_block_one_object_page_in_the_quota(void)
{
    /* Row 27: block 1's object page is charged to its owner. fsck must count it too, or a plain pack with a second
     * block in use reads as DAMAGED (pages_used one more than fsck's count). */
    ndfs_filesystem_t *fs = pack_with_block_one_in_use();
    ndfs_fsck_options_t o;
    ndfs_fsck_result_t r;

    TEST_ASSERT_NOT_NULL(fs);
    memset(&o, 0, sizeof(o));
    TEST_ASSERT_OK(ndfs_fsck_ex(fs, &o, &r));
    if (r.verdict != NDFS_FSCK_CLEAN) printf("\n%s\n", r.report);
    TEST_ASSERT_EQUAL(NDFS_FSCK_CLEAN, r.verdict);
    ndfs_fsck_result_free(&r);
    ndfs_close(fs);
    return 0;
}

static int test_number_above_an_empty_block_comes_from_the_position(void)
{
    /* Measured, lane 2 S3FN1-S3FN2 (nd-lang, 2026-12-20): F000-F512 made (F512 in block 2), then every block-1
     * file deleted: F512 is still FILE 512 in LIST-FILES and FILE-STATISTICS. The number is block*256 + entry with
     * the block from the position - not the rank of the block among the user's used blocks (that gave 256). */
    ndfs_filesystem_t *fs = create_pack("GAP", 6000);
    ndfs_filesystem_t *fs2 = NULL;
    ndfs_object_entry_t e;
    uint8_t *img = NULL;
    size_t n = 0;
    char path[64];
    int i;

    TEST_ASSERT_NOT_NULL(fs);
    TEST_ASSERT_OK(ndfs_give_object_blocks(fs, "SYSTEM", 2, NULL));
    for (i = 0; i <= 2 * NDFS_FILES_PER_OBJECT_BLOCK; i++) TEST_ASSERT_OK(put_file(fs, i));
    for (i = NDFS_FILES_PER_OBJECT_BLOCK; i < 2 * NDFS_FILES_PER_OBJECT_BLOCK; i++) {
        snprintf(path, sizeof(path), "SYSTEM/F%04d:DATA", i);
        TEST_ASSERT_OK(ndfs_delete_file(fs, path));
    }
    TEST_ASSERT_OK(ndfs_get_object_entry(fs, "F0512:DATA", "SYSTEM", &e));
    TEST_ASSERT_EQUAL(512, (int)e.file_number);
    TEST_ASSERT_OK(ndfs_to_buffer(fs, &img, &n));
    ndfs_close(fs);
    TEST_ASSERT_OK(ndfs_open_buffer_copy(img, n, true, &fs2));     /* the load pass numbers it again */
    free(img);
    TEST_ASSERT_OK(ndfs_get_object_entry(fs2, "F0512:DATA", "SYSTEM", &e));
    TEST_ASSERT_EQUAL(512, (int)e.file_number);
    TEST_ASSERT_OK(ndfs_get_object_entry(fs2, "F0255:DATA", "SYSTEM", &e));
    TEST_ASSERT_EQUAL(255, (int)e.file_number);
    ndfs_close(fs2);
    return 0;
}

static int test_block_fifteen_is_at_page_30720(void)
{
    /* The highest block a user can have (16 blocks, 0..15): block 15 of user 0 starts at 15*2048 = 30720. */
    ndfs_filesystem_t *fs = create_pack("B15", 20000);
    ndfs_object_entry_t e;
    int i;

    TEST_ASSERT_NOT_NULL(fs);
    TEST_ASSERT_OK(ndfs_give_object_blocks(fs, "SYSTEM", 15, NULL));
    for (i = 0; i <= 15 * NDFS_FILES_PER_OBJECT_BLOCK; i++) TEST_ASSERT_OK(put_file(fs, i));
    TEST_ASSERT_EQUAL(30720, object_page_of(fs, "F3840:DATA", "SYSTEM"));
    TEST_ASSERT_OK(ndfs_get_object_entry(fs, "F3840:DATA", "SYSTEM", &e));
    TEST_ASSERT_EQUAL(3840, (int)e.file_number);
    TEST_ASSERT_EQUAL(15, e.file_type_flags >> 12);
    TEST_ASSERT(!e.sintran_cannot_see);
    ndfs_close(fs);
    return 0;
}

static int test_old_and_new_on_one_disc_r8_takes_the_next_free_entry(void)
{
    /* A disc the old placement wrote (F0256 at page 512), then a file made the SINTRAN way: it takes block 1's
     * first entry, page 2048, FILE 256 - SINTRAN's own choice, since it cannot see F0256. R8 then finds that entry
     * taken and puts F0256 at the next free one, FILE 257, data kept. */
    size_t n = 0;
    uint8_t *img = old_way_image(&n);
    ndfs_filesystem_t *fs = NULL;
    ndfs_fsck_options_t o;
    ndfs_fsck_result_t r;
    ndfs_object_entry_t e;
    uint8_t byte = 0x42;
    uint8_t *data = NULL;
    size_t size = 0;

    TEST_ASSERT_NOT_NULL(img);
    TEST_ASSERT_OK(ndfs_open_buffer_copy(img, n, false, &fs));
    free(img);
    TEST_ASSERT_OK(ndfs_write_file(fs, "SYSTEM/NEWONE:DATA", &byte, 1));
    TEST_ASSERT_EQUAL(2048u * 32u, (uint32_t)object_page_of(fs, "NEWONE:DATA", "SYSTEM") * 32u);
    TEST_ASSERT_OK(ndfs_get_object_entry(fs, "NEWONE:DATA", "SYSTEM", &e));
    TEST_ASSERT_EQUAL(256, (int)e.file_number);
    TEST_ASSERT(!e.sintran_cannot_see);

    memset(&o, 0, sizeof(o));
    o.fix = true;
    o.force = true;
    TEST_ASSERT_OK(ndfs_fsck_ex(fs, &o, &r));
    ndfs_fsck_result_free(&r);

    TEST_ASSERT_OK(ndfs_get_object_entry(fs, "F0256:DATA", "SYSTEM", &e));
    TEST_ASSERT_EQUAL(2048u * 32u + 1u, e.object_index);
    TEST_ASSERT(!e.sintran_cannot_see);
    TEST_ASSERT_EQUAL(257, ndfs_oe_compute_file_number(e.object_index, 0));
    TEST_ASSERT_OK(ndfs_read_file(fs, "SYSTEM/F0256:DATA", &data, &size));
    TEST_ASSERT_EQUAL((int)sizeof(OLD_WAY_DATA), (int)size);
    TEST_ASSERT(memcmp(data, OLD_WAY_DATA, size) == 0);
    ndfs_free_data(data);
    TEST_ASSERT_OK(ndfs_get_object_entry(fs, "NEWONE:DATA", "SYSTEM", &e));
    TEST_ASSERT_EQUAL(2048u * 32u, e.object_index);
    ndfs_close(fs);
    return 0;
}

static int test_no_free_page_for_a_new_object_page_changes_nothing(void)
{
    /* A disc too small for block 1's object page: the 257th file cannot be made, and the refusal must leave the
     * free-page count as it was (no page half-taken by the sub-index or index page on the way). */
    ndfs_filesystem_t *fs = create_pack("FULL", 900);
    uint32_t before = 0, after = 0;
    ndfs_object_entry_t e;
    char path[64];
    uint8_t byte = 0x43;
    ndfs_error_t err = NDFS_OK;
    int i;

    TEST_ASSERT_NOT_NULL(fs);
    TEST_ASSERT_OK(ndfs_give_object_blocks(fs, "SYSTEM", 1, NULL));
    for (i = 0; i < NDFS_FILES_PER_OBJECT_BLOCK; i++) TEST_ASSERT_OK(put_file(fs, i));
    /* Fill what is left with files of a second user, until the disc says no. FILL reserves little; its
     * reservation grows on demand (the default), so only the disc can run out. */
    TEST_ASSERT_OK(ndfs_add_user(fs, "FILL", 10));
    for (i = 0; i < NDFS_FILES_PER_OBJECT_BLOCK && err == NDFS_OK; i++) {
        snprintf(path, sizeof(path), "FILL/Z%04d:DATA", i);
        err = ndfs_write_file(fs, path, &byte, 1);
    }
    TEST_ASSERT_EQUAL(NDFS_ERR_NO_SPACE, err);
    TEST_ASSERT_OK(ndfs_get_free_pages(fs, &before));
    /* The disc, not FILL's 256 entries, ran out (i < 256). The free count also holds the reserved blocks 1-6, which
     * a new image leaves clear in the bit file and which are never handed out (fsck: "6 of the reserved blocks 0-6
     * are not marked used"); measured here: 6 free when the disc said no. */
    TEST_ASSERT(i < NDFS_FILES_PER_OBJECT_BLOCK);
    if (before > 8) printf("free pages left: %u\n", (unsigned)before);
    TEST_ASSERT(before <= 8);
    TEST_ASSERT_EQUAL(NDFS_ERR_NO_SPACE, put_file(fs, NDFS_FILES_PER_OBJECT_BLOCK));
    TEST_ASSERT_OK(ndfs_get_free_pages(fs, &after));
    TEST_ASSERT_EQUAL(before, after);
    TEST_ASSERT(ndfs_get_object_entry(fs, "F0256:DATA", "SYSTEM", &e) != NDFS_OK);
    ndfs_close(fs);
    return 0;
}

void run_object_block_tests(void)
{
    TEST_SUITE_BEGIN("Object Block Tests");
    RUN_TEST(test_default_user_has_one_block);
    RUN_TEST(test_byte47_roundtrip);
    RUN_TEST(test_file_number_vector);
    RUN_TEST(test_give_adds_to_the_maximum);
    RUN_TEST(test_give_refuses_past_sixteen);
    RUN_TEST(test_give_rejects_an_overshoot_rather_than_clamping);
    RUN_TEST(test_give_validates_its_arguments);
    RUN_TEST(test_take_refuses_to_orphan_files);
    RUN_TEST(test_creating_file_257_allocates_a_second_block);
    RUN_TEST(test_soft_limit_is_distinguishable_from_the_hard_one);
    RUN_TEST(test_file_numbers_are_contiguous_across_the_boundary);
    RUN_TEST(test_subindex_links_index_pages_as_indexed);
    RUN_TEST(test_delete_of_the_last_entry_gives_its_object_page_back);
    RUN_TEST(test_take_drops_empty_blocks_and_refuses_used_ones);
    RUN_TEST(test_take_refuses_a_full_block_above_an_empty_one);
    RUN_TEST(test_block_one_is_at_page_b2048_plus_u8);
    RUN_TEST(test_user_eight_block_one_is_at_page_2112);
    RUN_TEST(test_k_record_placement_is_still_there_as_an_option);
    RUN_TEST(test_highest_user_block_one_is_at_page_4088);
    RUN_TEST(test_fsck_counts_block_one_object_page_in_the_quota);
    RUN_TEST(test_number_above_an_empty_block_comes_from_the_position);
    RUN_TEST(test_block_fifteen_is_at_page_30720);
    RUN_TEST(test_old_and_new_on_one_disc_r8_takes_the_next_free_entry);
    RUN_TEST(test_no_free_page_for_a_new_object_page_changes_nothing);
    RUN_TEST(test_block_one_entry_carries_its_block_in_word_16);
    RUN_TEST(test_old_way_file_is_listed_read_and_marked);
    RUN_TEST(test_fsck_moves_an_old_way_file_where_sintran_looks);
}
