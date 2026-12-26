/**
 * Main test runner for NDFS C library.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 1985-2026 Ronny Hansen
 */

#include "test_framework.h"

int tf_tests_run    = 0;
int tf_tests_passed = 0;
int tf_tests_failed = 0;

/* Suite declarations */
extern void run_endian_tests(void);
extern void run_nd_time_tests(void);
extern void run_block_pointer_tests(void);
extern void run_master_block_tests(void);
extern void run_bit_file_tests(void);
extern void run_user_entry_tests(void);
extern void run_object_entry_tests(void);
extern void run_object_block_tests(void);
extern void run_filesystem_tests(void);
extern void run_image_creator_tests(void);
extern void run_boot_loader_tests(void);
extern void run_sintran_tests(void);
extern void run_sintran_identity_tests(void);
extern void run_sintran_segments_tests(void);
extern void run_write_comprehensive_tests(void);
extern void run_fsck_tests(void);
extern void run_alloc_rules_tests(void);
extern void run_open_file_tests(void);
extern void run_object_update_tests(void);
extern void run_file_access_tests(void);
extern void run_same_name_different_type_tests(void);
extern void run_contiguous_file_tests(void);
extern void run_xat_tests(void);
extern void run_xat_copy_tests(void);
extern void run_parity_tests(void);
extern void run_wildmatch_tests(void);
extern void run_golden_tests(void);
extern void run_backend_stdio_tests(void);
extern void run_damaged_media_tests(void);
extern void run_user_row_tests(void);
extern void run_ndtool_image_file_tests(void);

int main(void)
{
    printf("NDFS C Library Tests\n");
    printf("========================================\n");

    run_endian_tests();
    run_nd_time_tests();
    run_block_pointer_tests();
    run_master_block_tests();
    run_bit_file_tests();
    run_user_entry_tests();
    run_object_entry_tests();
    run_object_block_tests();
    run_filesystem_tests();
    run_image_creator_tests();
    run_boot_loader_tests();
    run_sintran_tests();
    run_sintran_identity_tests();
    run_sintran_segments_tests();
    run_write_comprehensive_tests();
    run_fsck_tests();
    run_alloc_rules_tests();
    run_contiguous_file_tests();
    run_xat_tests();
    run_xat_copy_tests();
    run_parity_tests();
    run_wildmatch_tests();
    run_golden_tests();
    run_backend_stdio_tests();
    run_damaged_media_tests();
    run_user_row_tests();
    run_ndtool_image_file_tests();
    run_open_file_tests();
    run_object_update_tests();
    run_file_access_tests();
    run_same_name_different_type_tests();

    TEST_SUITE_REPORT();

    return tf_tests_failed > 0 ? 1 : 0;
}
