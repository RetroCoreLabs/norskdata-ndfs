/**
 * NDFS filesystem: opaque handle for reading and writing NDFS disk images.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 1985-2026 Ronny Hansen
 * RetroCore Labs - https://github.com/RetroCoreLabs
 */

#ifndef NDFS_FILESYSTEM_H
#define NDFS_FILESYSTEM_H

#include "master_block.h"
#include "bit_file.h"
#include "user_entry.h"
#include "object_entry.h"
#include "xat.h"
#include "block_io.h"   /* ndfs_block_io, ndfs_open_block, ndfs_open_file */

#ifdef __cplusplus
extern "C" {
#endif

/** Opaque filesystem handle.
 *  (Guard matches block_io.h so the shared typedef appears once under C99.) */
#ifndef NDFS_FILESYSTEM_T_DEFINED
#define NDFS_FILESYSTEM_T_DEFINED
typedef struct ndfs_filesystem ndfs_filesystem_t;
#endif

/* ── Lifecycle ───────────────────────────────────────────────────── */

/**
 * Open an NDFS image from a caller-owned buffer.
 * The caller must keep the buffer alive and valid for the lifetime
 * of the filesystem handle.  The library does NOT copy the buffer.
 *
 * @param data       Pointer to disk image bytes.
 * @param size       Size in bytes (must be a multiple of NDFS_PAGE_SIZE).
 * @param read_only  If true, write operations return NDFS_ERR_READ_ONLY.
 * @param out_fs     Receives the filesystem handle.
 */
ndfs_error_t ndfs_open_buffer(const uint8_t *data, size_t size,
                              bool read_only,
                              ndfs_filesystem_t **out_fs);

/**
 * Open an NDFS image by copying the buffer.
 * The library owns the copy; caller may free the original immediately.
 */
ndfs_error_t ndfs_open_buffer_copy(const uint8_t *data, size_t size,
                                   bool read_only,
                                   ndfs_filesystem_t **out_fs);

/**
 * Close a filesystem and free all associated resources.
 * Safe to call with NULL.
 */
void ndfs_close(ndfs_filesystem_t *fs);

/* ── Read operations ─────────────────────────────────────────────── */

/**
 * Get the parsed master block (read-only pointer; valid while fs is open).
 */
ndfs_error_t ndfs_get_master_block(const ndfs_filesystem_t *fs,
                                   const ndfs_master_block_t **out);

/**
 * Get the volume/directory name.
 * @param buf      Destination buffer.
 * @param buf_len  Must be >= NDFS_NAME_MAX + 1.
 */
ndfs_error_t ndfs_get_directory_name(const ndfs_filesystem_t *fs,
                                     char *buf, size_t buf_len);

/**
 * List directory contents.
 * - path="" or "/": lists users as directories.
 * - path="USERNAME": lists that user's files.
 *
 * @param out_entries   Receives malloc'd array of entries.
 * @param out_count     Receives number of entries.
 */
ndfs_error_t ndfs_list_directory(const ndfs_filesystem_t *fs,
                                 const char *path,
                                 ndfs_file_entry_t **out_entries,
                                 size_t *out_count);

/** Free an entries array returned by ndfs_list_directory(). */
void ndfs_free_entries(ndfs_file_entry_t *entries);

/** Parity mode for read/write operations. */
typedef enum {
    NDFS_PARITY_NONE  = 0,  /**< No parity handling (raw bytes). */
    NDFS_PARITY_STRIP = 1,  /**< Strip parity: clear bit 7 (for reading ND text as ASCII). */
    NDFS_PARITY_SET   = 2   /**< Set even parity: bit 7 set so total 1-bits is even. */
} ndfs_parity_mode_t;

/**
 * Read a file's contents.
 * @param path      "USERNAME/FILENAME:TYPE" or "FILENAME:TYPE"
 * @param out_data  Receives malloc'd data buffer.
 * @param out_size  Receives data size in bytes.
 */
ndfs_error_t ndfs_read_file(const ndfs_filesystem_t *fs,
                            const char *path,
                            uint8_t **out_data,
                            size_t *out_size);

/**
 * Read a file's contents with parity handling.
 * @param path      "USERNAME/FILENAME:TYPE" or "FILENAME:TYPE"
 * @param parity    NDFS_PARITY_NONE, NDFS_PARITY_STRIP, or NDFS_PARITY_SET.
 * @param out_data  Receives malloc'd data buffer.
 * @param out_size  Receives data size in bytes.
 */
ndfs_error_t ndfs_read_file_parity(const ndfs_filesystem_t *fs,
                                   const char *path,
                                   ndfs_parity_mode_t parity,
                                   uint8_t **out_data,
                                   size_t *out_size);

/** Free data returned by ndfs_read_file(). */
void ndfs_free_data(uint8_t *data);

/* ── Raw disk pages ───────────────────────────────────────────────────
 * SINTRAN addresses its segment files by disk page (the kernel's DBLST /
 * ABLPAGE tables plus the segment's MADR), not by NDFS file, so the SINTRAN
 * segment tools read and write pages directly. A page is NDFS_PAGE_SIZE bytes. */

/** Image size in whole pages. */
uint32_t ndfs_get_total_pages(const ndfs_filesystem_t *fs);

/** Copy disk page @p page into @p out (NDFS_PAGE_SIZE bytes). NDFS_ERR_OUT_OF_RANGE past the end. */
ndfs_error_t ndfs_read_disk_page(const ndfs_filesystem_t *fs, uint32_t page, uint8_t *out);

/** Overwrite disk page @p page with @p data (NDFS_PAGE_SIZE bytes). No allocation
 *  check is made: the caller must know the page belongs to what it is writing. */
ndfs_error_t ndfs_write_disk_page(ndfs_filesystem_t *fs, uint32_t page, const uint8_t *data);

/* ── Write operations ────────────────────────────────────────────── */

/**
 * An explicit list of a file's sparse holes, as ascending LOGICAL page indices.
 *
 * A hole is a deliberate property of a file, so it has to be stated. It is NOT
 * inferred from the data: a page of zeros is a page of zeros, and writing it as
 * a hole changes what the file IS. The two are indistinguishable when read back
 * through this library, but they are not the same on the pack, and SINTRAN can
 * tell: READ-BI and READ-PROGFILE fail on a hole with
 *
 *     NO SUCH PAGE
 *     ERROR IN ACCESSING INPUT FILE
 *
 * so a :BPUN/:PROG copied in with holes invented from its zero pages is a file
 * the machine cannot load. Genuine ND media bear this out -- a 128 KB PIOC bank
 * dump is fully allocated even where the bank is empty.
 *
 * The only legitimate source of this list is a file that recorded the holes of
 * the original: the XAT sidecar's "ndfs.holes" key (see xat.h).
 */
typedef struct {
    const uint32_t *pages; /**< ascending logical page indices; may be NULL when count == 0 */
    size_t          count; /**< number of entries in `pages` */
} ndfs_hole_list_t;

/**
 * Write (create or overwrite) a file. Every logical page is allocated a real
 * disk block, including pages that are entirely zero. Only a file with exactly
 * this name and type is overwritten: "NAME" and "NAME:TEXT" are two files.
 * @param path       "USERNAME/FILENAME:TYPE" or "FILENAME:TYPE"
 * @param file_data  The raw bytes to write.
 * @param file_size  Number of bytes.
 */
ndfs_error_t ndfs_write_file(ndfs_filesystem_t *fs,
                             const char *path,
                             const uint8_t *file_data,
                             size_t file_size);

/**
 * Write (create or overwrite) a file, leaving the named logical pages as sparse
 * holes. Every page NOT in `holes` gets a real disk block, whatever it contains.
 *
 * Use this only to restore holes recorded from an original (XAT "ndfs.holes").
 * Pass NULL, or a list with count == 0, for a fully allocated file -- which is
 * what ndfs_write_file() does.
 *
 * @param holes  Ascending logical page indices to leave unallocated, or NULL.
 *               Indices at or beyond the file's page count are ignored.
 */
ndfs_error_t ndfs_write_file_holes(ndfs_filesystem_t *fs,
                                   const char *path,
                                   const uint8_t *file_data,
                                   size_t file_size,
                                   ndfs_parity_mode_t parity,
                                   const ndfs_hole_list_t *holes);

/**
 * Create an empty contiguous file occupying a fixed run of `pages` pages.
 *
 * This is SINTRAN's "@CREATE-FILE name pages" -- the form that produces a file
 * the machine reports as CONTINUOUS FILE. Every page is allocated up front and
 * the pages are consecutive on the pack, but the file itself is created empty
 * (bytes_in_file is 0).
 *
 * The reservation is fixed for the life of the file. A later write of more
 * than `pages` pages returns NDFS_ERR_NO_SPACE instead of growing the file or
 * converting it to an indexed one: the pages following the run belong to other
 * files and cannot be claimed, which is why SINTRAN cannot grow one either.
 *
 * @param path   "USERNAME/FILENAME:TYPE" or "FILENAME:TYPE"
 * @param pages  Number of pages to reserve. Must be at least 1.
 * @return NDFS_OK, NDFS_ERR_INVALID_ARG (no file name, or pages == 0),
 *         NDFS_ERR_ALREADY_EXISTS, NDFS_ERR_NOT_FOUND (no such user),
 *         NDFS_ERR_NO_SPACE (no free run that long, or the object table is
 *         full), or NDFS_ERR_READ_ONLY.
 */
ndfs_error_t ndfs_create_contiguous_file(ndfs_filesystem_t *fs,
                                         const char *path,
                                         uint32_t pages);

/**
 * Write (create or overwrite) a file with parity handling.
 * @param path       "USERNAME/FILENAME:TYPE" or "FILENAME:TYPE"
 * @param file_data  The raw bytes to write.
 * @param file_size  Number of bytes.
 * @param parity     NDFS_PARITY_NONE, NDFS_PARITY_STRIP, or NDFS_PARITY_SET.
 */
ndfs_error_t ndfs_write_file_parity(ndfs_filesystem_t *fs,
                                    const char *path,
                                    const uint8_t *file_data,
                                    size_t file_size,
                                    ndfs_parity_mode_t parity);

/**
 * Write (create or overwrite) a file with full control: parity, sparse
 * holes, AND an access-bits override for a newly-created file. This is the
 * one real writer -- ndfs_write_file(), ndfs_write_file_holes() and
 * ndfs_write_file_parity() are thin wrappers over it with `access_bits` NULL
 * (inherit the owning user's default file access, or NDFS_ACCESS_DEFAULT
 * when the user carries none).
 *
 * `access_bits`, when non-NULL, overrides that inheritance outright and
 * ONLY affects a file being newly created -- overwriting an existing file
 * never touches its access_bits (mirrors update_existing_file, which never
 * did either). Ignored entirely on an overwrite.
 *
 * PASS NDFS_ACCESS_PUBLIC_READ WHEN BUILDING DISTRIBUTION MEDIA. A user
 * created by a real SINTRAN carries default_file_access 0x03FF -- owner and
 * friends everything, PUBLIC NOTHING -- so files inherited from it are
 * invisible to every other user, SYSTEM included, and @LIST-FILES from
 * SYSTEM prints nothing while the pack itself is perfectly valid. Measured
 * on a real ND product floppy (210580B01-XX-01D): every file on it carries
 * 0x07FF, the same owner/friend rights plus PUBLIC READ (see
 * NDFS_ACCESS_PUBLIC_READ in object_entry.h for the full measurement).
 *
 * @param holes        Ascending logical page indices to leave unallocated,
 *                      or NULL -- see ndfs_write_file_holes().
 * @param access_bits  15-bit access word to stamp on a newly-created file
 *                      (see object_entry.h for the OWN/FRIEND/PUBLIC tier
 *                      layout), or NULL to inherit the owning user's
 *                      default.
 */
ndfs_error_t ndfs_write_file_full(ndfs_filesystem_t *fs,
                                  const char *path,
                                  const uint8_t *file_data,
                                  size_t file_size,
                                  ndfs_parity_mode_t parity,
                                  const ndfs_hole_list_t *holes,
                                  const uint16_t *access_bits);

/**
 * Delete a file. The path names the file with its type: "USER/NAME" is the file without a type,
 * never "USER/NAME:TEXT".
 * @return NDFS_OK, or NDFS_ERR_NOT_FOUND when no file has exactly that name and type.
 */
ndfs_error_t ndfs_delete_file(ndfs_filesystem_t *fs, const char *path);

/**
 * Rename a file. The file stays with its user; a user in new_path is not used.
 * @return NDFS_OK, NDFS_ERR_NOT_FOUND, or NDFS_ERR_ALREADY_EXISTS when the user has another file
 *         with the new name and type (compared as stored: 16 and 4 characters).
 */
ndfs_error_t ndfs_rename(ndfs_filesystem_t *fs,
                         const char *old_path,
                         const char *new_path);

/* ── User management ─────────────────────────────────────────────── */

/**
 * Get all users.
 * @param out_users  Receives malloc'd array of user entries.
 * @param out_count  Receives number of entries.
 */
ndfs_error_t ndfs_get_users(const ndfs_filesystem_t *fs,
                            ndfs_user_entry_t **out_users,
                            size_t *out_count);

/** Free users array returned by ndfs_get_users(). */
void ndfs_free_users(ndfs_user_entry_t *users);

/** Add a new user. Returns NDFS_ERR_ALREADY_EXISTS or NDFS_ERR_NO_SLOTS. */
ndfs_error_t ndfs_add_user(ndfs_filesystem_t *fs,
                           const char *name,
                           uint32_t reserved_pages);

/**
 * Choose what a write does when the user's reserved pages are not enough.
 *
 * Default (strict = false): the reservation is raised to fit, as long as the pack has the pages. Host tools that copy
 * files onto an image rely on this.
 * Strict (strict = true): refused with NDFS_ERR_QUOTA and nothing written, as SINTRAN does (error 75B; CUSED, S3FS
 * 055227B-055240B; nd-lang docs/measurements/s3fs-vs-ndfs-c-2026-12-19.md row 45). For sintranx and for tests of
 * SINTRAN's behaviour.
 */
ndfs_error_t ndfs_set_strict_quota(ndfs_filesystem_t *fs, bool strict);

/**
 * Where a user's object block past block 0 goes in the object file.
 *
 * NDFS_PLACEMENT_SINTRAN (the default): block b of user u is object-file pages b*2048 + u*8 .. +7, the same slot
 *   (u mod 64) as block 0, four groups of 512 pages higher per block. Measured on SINTRAN III VSX/500 L (lane 2
 *   OBG7) and K (lane 2 OBGK1 on nd100x BIGDISK0-K-100.IMG), nd-lang
 *   docs/measurements/object-blocks-on-disc-2026-12-19.md sections 5 and 5c, commit 8b9885d22; carve TAOBL
 *   145101B-145110B, ROBJE 055607B-055611B.
 * NDFS_PLACEMENT_K_RECORD: the older rule of docs/NDFS-OBJECT-BLOCKS-SPEC.md section 6.1 - the first higher group
 *   of 512 pages whose slot is free and is not another existing user's home. NOT what SINTRAN K or L does
 *   (OBGK1, nd-lang 8b9885d22). Kept as an option that nothing uses by default (Ronny, 2026-12-19).
 */
typedef enum {
    NDFS_PLACEMENT_SINTRAN  = 0,
    NDFS_PLACEMENT_K_RECORD = 1
} ndfs_block_placement_t;

/**
 * Choose the placement rule for object blocks made from now on. Blocks already on the disc stay where they are.
 *
 * @param fs         The open file system.
 * @param placement  NDFS_PLACEMENT_SINTRAN (the default) or NDFS_PLACEMENT_K_RECORD.
 * @return NDFS_OK, or NDFS_ERR_NULL_PTR for a null fs, NDFS_ERR_INVALID_ARG for an unknown value.
 */
ndfs_error_t ndfs_set_object_block_placement(ndfs_filesystem_t *fs, ndfs_block_placement_t placement);

/** Remove a user (fails with NDFS_ERR_HAS_FILES if user has files). */
ndfs_error_t ndfs_remove_user(ndfs_filesystem_t *fs, uint8_t index);

/** Update a user's page quota. */
ndfs_error_t ndfs_update_user_quota(ndfs_filesystem_t *fs,
                                    uint8_t index,
                                    uint32_t new_pages);

/** Clear a user's password (set to 0). Can pass index or name. */
ndfs_error_t ndfs_clear_user_password(ndfs_filesystem_t *fs, const char *name);

ndfs_error_t ndfs_clear_user_password_by_index(ndfs_filesystem_t *fs,
                                               uint8_t index);

/** Release a directory that was left entered: clear bit 15 of the Extended Info Block
 *  flag word (NDFS_EXT_FLAG_ENTERED) and the last system number, then store a fresh
 *  checksum. Bits 0-14 of the flag word are kept. This is what SINTRAN's own release
 *  does (REENB, BSET ZRO 170). Only call it when no emulator or SINTRAN has the image
 *  entered. Returns NDFS_OK also when nothing was set; *was_entered, *was_system
 *  (either may be NULL) report what was found before the change. */
ndfs_error_t ndfs_release_directory(ndfs_filesystem_t *fs, bool *was_entered,
                                    uint16_t *was_system);

/* ── Friends ─────────────────────────────────────────────────────────
 *
 * A user has 0..NDFS_MAX_FRIENDS friends, stored in that user's own entry.
 * A friend grants a specific other user a set of rights (RWACD) to this
 * user's files. The owner and friend may be given by name OR by a decimal
 * user index (0-255); a numeric string is treated as an index. */

/** One entry returned by ndfs_list_friends. */
typedef struct {
    uint8_t  index;                  /* friend's user index */
    char     name[NDFS_NAME_MAX + 1];/* friend's user name, or "" if no such user */
    uint16_t bits;                   /* raw 16-bit friend entry */
    char     perms[6];               /* "RWACD" / "-----" */
} ndfs_friend_info_t;

/**
 * List a user's friends. *out_friends is a malloc'd array of *out_count
 * entries (free with ndfs_free_friends); both are set to NULL/0 if the user
 * has no friends. Returns NDFS_ERR_NOT_FOUND if the user does not exist.
 */
ndfs_error_t ndfs_list_friends(const ndfs_filesystem_t *fs, const char *user_ref,
                               ndfs_friend_info_t **out_friends, size_t *out_count);

/** Free the array returned by ndfs_list_friends. */
void ndfs_free_friends(ndfs_friend_info_t *friends);

/**
 * Add a friend to a user with the given permission letters (e.g. "RWA";
 * NULL/empty defaults to "RWA"). Errors: NDFS_ERR_NOT_FOUND (owner/friend
 * unknown), NDFS_ERR_ALREADY_EXISTS (already a friend), NDFS_ERR_NO_SLOTS
 * (all 8 slots used), NDFS_ERR_INVALID_ARG (bad permission letters).
 * Persists by writing only the owner's user page.
 */
ndfs_error_t ndfs_add_friend(ndfs_filesystem_t *fs, const char *user_ref,
                             const char *friend_ref, const char *perms);

/**
 * Remove a friend from a user. Returns NDFS_ERR_NOT_FOUND if the owner does
 * not exist or the friend is not in the list. Persists the owner's page.
 */
ndfs_error_t ndfs_remove_friend(ndfs_filesystem_t *fs, const char *user_ref,
                                const char *friend_ref);

/**
 * Change the rights of a user's EXISTING friend: the @SET-FRIEND-ACCESS
 * equivalent (SINTRAN III Reference Manual ND-60.128.5). @p rights is one
 * SINTRAN access field (see ndfs_parse_access_rights); NULL or "" means no
 * change, as in SINTRAN, and writes nothing. The friend stays on the list
 * even with "N". Errors: NDFS_ERR_NOT_FOUND (owner unknown, or the friend is
 * not on the owner's list - use ndfs_add_friend for a new one),
 * NDFS_ERR_INVALID_ARG (bad letters). Persists the owner's user page.
 */
ndfs_error_t ndfs_set_friend_access(ndfs_filesystem_t *fs, const char *user_ref,
                                    const char *friend_ref, const char *rights);

/* ── Access rights in SINTRAN's own form ─────────────────────────────
 *
 * SINTRAN writes access as one field per tier: "N" for no access, or any
 * combination of R read, W write, A append, C common, D directory; "N" must
 * stand alone (@SET-FILE-ACCESS rule 2, ND-60.128.5). The commands that set
 * all three tiers take them in the order PUBLIC, FRIEND, OWN, and an empty
 * field means "no change":
 *   @SET-FILE-ACCESS F-1:DATA N,N,RWACD
 *   @SET-DEFAULT-FILE-ACCESS N,RWA,RWACD
 */

/**
 * Parse one SINTRAN access field into a 5-bit tier value (NDFS_ACC_* bits).
 * Letters in any order and case; "N" gives 0. Errors: NDFS_ERR_INVALID_ARG
 * for an empty field, an unknown letter, or N together with other letters.
 */
ndfs_error_t ndfs_parse_access_rights(const char *s, uint8_t *out_rights);

/**
 * Apply "<public>,<friend>,<own>" to a 15-bit access word. A missing or empty
 * field keeps that tier as it is in @p old ("N,,RWACD" changes PUBLIC and
 * OWN only). Errors: NDFS_ERR_INVALID_ARG (bad field, more than three).
 */
ndfs_error_t ndfs_apply_access_triple(uint16_t old, const char *triple,
                                      uint16_t *out_bits);

/**
 * Set a user's DEFAULT file access: the access word a file gets when the
 * user creates it (user entry offset 40). The @SET-DEFAULT-FILE-ACCESS
 * equivalent. Existing files keep their own access. Persists the user page.
 * Errors: NDFS_ERR_NOT_FOUND (no such user), NDFS_ERR_READ_ONLY.
 */
ndfs_error_t ndfs_set_default_file_access(ndfs_filesystem_t *fs,
                                          const char *user_ref,
                                          uint16_t access_bits);

/** Read a user's default file access word. NDFS_ERR_NOT_FOUND if no such user. */
ndfs_error_t ndfs_get_default_file_access(const ndfs_filesystem_t *fs,
                                          const char *user_ref,
                                          uint16_t *out_bits);

/* ── Read operations (extended) ──────────────────────────────────── */

/**
 * Check if a file exists at the given path.
 * @param path       "USERNAME/FILENAME:TYPE" or "FILENAME:TYPE"
 * @param out_exists Receives true if the file exists.
 */
ndfs_error_t ndfs_file_exists(const ndfs_filesystem_t *fs, const char *path,
                              bool *out_exists);

/**
 * Get metadata for a file (without reading its contents).
 * @param path      "USERNAME/FILENAME:TYPE" or "FILENAME:TYPE"
 * @param out_entry Receives the file entry metadata.
 */
ndfs_error_t ndfs_get_metadata(const ndfs_filesystem_t *fs, const char *path,
                               ndfs_file_entry_t *out_entry);

/* ── User query (extended) ──────────────────────────────────────── */

/**
 * Get a single user by index.
 * @param index    The user index to look up.
 * @param out_user Receives the user entry.
 */
ndfs_error_t ndfs_get_user(const ndfs_filesystem_t *fs, uint8_t index,
                           ndfs_user_entry_t *out_user);

/* ── Object blocks: files per user ──────────────────────────────────
 *
 * A user's file entries live in OBJECT BLOCKS of 256 files each. A user gets
 * one when created and may be granted up to NDFS_MAX_OBJECT_BLOCKS (16), giving
 * the SINTRAN version-K ceiling of 4096 files. The counts live in the two
 * zero-based nibbles of user-entry byte 47 (MXOBL high, ACOBL low).
 *
 * Blocks are allocated ON DEMAND as files are created, so the allocated count
 * climbs by itself; only the MAXIMUM needs an operator.
 *
 * See docs/NDFS-OBJECT-BLOCKS-SPEC.md.
 */

/** A user's object-block position: what they hold and what they may hold. */
typedef struct {
    char     user_name[NDFS_NAME_MAX + 1]; /**< The user area described.        */
    uint8_t  user_index;                   /**< Index in the user file.         */
    uint8_t  allocated_object_blocks;      /**< ACOBL - blocks in use, 1..max.  */
    uint8_t  max_object_blocks;            /**< MXOBL - blocks permitted, 1..16.*/
    uint32_t files_in_use;                 /**< Entries present for this user.  */
    uint32_t max_files;                    /**< MXOBL * 256. What SINTRAN calls
                                            *   MAXIMUM NUMBER OF FILES.        */
    uint32_t allocated_files;              /**< ACOBL * 256 - capacity without
                                            *   allocating another block.       */
    uint8_t  grantable_blocks;             /**< 16 - MXOBL. Zero means the user
                                            *   is at the hard ceiling.         */
} ndfs_object_block_info_t;

/**
 * Grant a user additional object blocks, raising the number of files they may hold.
 *
 * The library equivalent of the SINTRAN operator command
 * @GIVE-OBJECT-BLOCKS (<directory>:)<user>,<count>, which likewise ADDS to the
 * maximum rather than setting it. Each block is 256 files, so granting 3 blocks
 * to a default user takes the ceiling from 256 to 1024 - exactly what
 * @USER-STATISTICS then reports as MAXIMUM NUMBER OF FILES.
 *
 * VERIFIED on a live SINTRAN III K pack: user BIGMAN went from 256 to 1024 after
 * @GIVE-OBJECT-BLOCKS BIGMAN,3, and byte 47 read back 0x31 = MXOBL 4.
 *
 * What this deliberately does NOT do:
 *   - It does not allocate the blocks. Only the MAXIMUM moves; a block is
 *     allocated the first time a file needs it, as SINTRAN does.
 *   - It does not reserve disk pages. Object blocks cap the NUMBER of files,
 *     not their size; page quota is separate (@GIVE-USER-SPACE).
 *   - It does not convert an Indexed object file to SubIndexed. A second block
 *     lives at page 512 and up, which an Indexed object file cannot address, so
 *     growth into it fails later - when a file actually needs the block.
 *
 * @param fs        The file system, opened read-write.
 * @param user_name User name, case-insensitive.
 * @param count     Object blocks to ADD. Must be 1 or more.
 * @param out_max   Receives the new maximum, 2..16. May be NULL.
 *
 * @return NDFS_OK on success.
 *         NDFS_ERR_NOT_FOUND      no such user.
 *         NDFS_ERR_INVALID_ARG    count below 1.
 *         NDFS_ERR_OUT_OF_RANGE   the grant would pass 16 blocks. Nothing is
 *                                 changed; call ndfs_get_object_block_info() to
 *                                 find how many are still grantable.
 *         NDFS_ERR_READ_ONLY      the file system is read-only.
 */
ndfs_error_t ndfs_give_object_blocks(ndfs_filesystem_t *fs, const char *user_name,
                                     uint32_t count, uint8_t *out_max);

/**
 * Lower a user's object-block maximum: SINTRAN's TAKE-OBJECT-BLOCKS.
 *
 * As SINTRAN III L does it (TAOBL/GIOBL, S3FS 145064B-145153B, carved in NDInsight
 * tools/sintran-segment-carver/versions/L-VSX-500/re/file-system-s3fs/routines/144771-GIOBL; measured
 * on lane 2, nd-lang docs/measurements/object-blocks-on-disc-2026-12-19.md): the maximum may not go
 * below 1; blocks above the new maximum must hold no files, and when they are empty the allocated
 * count drops with the maximum. Nothing is written when it is refused.
 *
 * @param fs        The file system, opened read-write.
 * @param user_name User name, case-insensitive.
 * @param count     Object blocks to remove. Must be 1 or more.
 * @param out_max   Receives the new maximum. May be NULL.
 *
 * @return NDFS_OK on success.
 *         NDFS_ERR_NOT_FOUND      no such user.
 *         NDFS_ERR_INVALID_ARG    count below 1.
 *         NDFS_ERR_OUT_OF_RANGE   the maximum would go below 1 (SINTRAN 174B,
 *                                 ILLEGAL PARAMETER).
 *         NDFS_ERR_HAS_FILES      a block above the new maximum holds files
 *                                 (SINTRAN 052B, USER HAS FILES).
 *         NDFS_ERR_READ_ONLY      the file system is read-only.
 */
ndfs_error_t ndfs_take_object_blocks(ndfs_filesystem_t *fs, const char *user_name,
                                     uint32_t count, uint8_t *out_max);

/**
 * Report a user's object-block position.
 *
 * This is the query a tool needs in order to explain "why can I not add another
 * file": a user whose files_in_use has reached max_files cannot take another,
 * and grantable_blocks says whether anything can be done about it.
 *
 * @param fs        The file system.
 * @param user_name User name, case-insensitive.
 * @param out_info  Receives the report.
 *
 * @return NDFS_OK, or NDFS_ERR_NOT_FOUND when no such user exists.
 */
ndfs_error_t ndfs_get_object_block_info(const ndfs_filesystem_t *fs,
                                        const char *user_name,
                                        ndfs_object_block_info_t *out_info);

/**
 * Get the list of data-block IDs that make up a file, in order.
 * Walks contiguous / indexed / sub-indexed allocation. A block ID of 0 marks
 * a sparse hole. The caller must free(*out_blocks).
 *
 * @param path        File path "USER/NAME:TYPE".
 * @param out_blocks  Receives a malloc'd array of block IDs.
 * @param out_count   Receives the number of entries.
 */
ndfs_error_t ndfs_get_file_blocks(const ndfs_filesystem_t *fs, const char *path,
                                  uint32_t **out_blocks, size_t *out_count);

/**
 * Overwrite @p len bytes at file-relative byte offset @p file_offset within an
 * existing file, IN PLACE, touching only the page(s) that overlap the region.
 * The file's allocation is never changed, so this is safe on a large contiguous
 * system file (e.g. SEGFIL0) where a full rewrite could reallocate. The region
 * may straddle a page boundary.
 *
 * Errors: NDFS_ERR_NOT_FOUND (no such file), NDFS_ERR_READ_ONLY,
 * NDFS_ERR_OUT_OF_RANGE (region extends past the file), NDFS_ERR_CORRUPT
 * (the region overlaps a sparse hole).
 */
ndfs_error_t ndfs_patch_file_region(ndfs_filesystem_t *fs, const char *path,
                                    size_t file_offset,
                                    const uint8_t *data, size_t len);

/**
 * Set the 15-bit access word for a file and persist the change.
 * @param path         File path "USER/NAME:TYPE".
 * @param access_bits  New access word (3x5-bit OWN/FRIEND/PUBLIC tiers).
 */
ndfs_error_t ndfs_set_file_access(ndfs_filesystem_t *fs, const char *path,
                                  uint16_t access_bits);

/**
 * Work out what one user may do with a file, as SINTRAN's GFIAC (S3FS 057771B) does.
 *
 * This only answers the question; no other call of this library checks it. Every other call is still a full-rights
 * operator call.
 *
 * The rules, measured on lane 2 and read in the carve (nd-lang docs/measurements/s3fs-vs-ndfs-c-2026-12-19.md row
 * 76 and the runs below it):
 *  - the owner (the same user in the same directory) gets the file's owner group only;
 *  - a friend (an in-use slot of the owner's 8 that names the user) gets the file's friend group AND the slot's
 *    own rights;
 *  - everyone else, SYSTEM included, gets the public group;
 *  - none of these falls back to public;
 *  - a user in another directory is looked up in this one by his EXACT name (GUSEN 055111B, GUSEI 053740B,
 *    COMPS 041552B; GFIAC 060035B-060047B). Found with an index other than 0, the owner's friend slots are matched
 *    against that index; he is never the owner. Not found, found only as an abbreviation, or index 0: public;
 *  - when bit 3 of the device's field 13B is set, every group is cut to read and common. What that bit means is not
 *    known; it is not the drive's write protection.
 *
 * @param fs                The file system.
 * @param path              The file, "USER/NAME:TYPE".
 * @param cuser             The user as SINTRAN's CUSER holds it: the directory index in the high byte, the user
 *                          index in the low byte.
 * @param user_name         The user's name as his own directory stores it. Used only when he is in another
 *                          directory (the high byte of cuser is not directory_index); may be NULL otherwise.
 * @param directory_index   This pack's directory index in the running SINTRAN (the high byte of the file's
 *                          object index).
 * @param device_field_13b  Field 13B of the device-table entry of the device the pack is on.
 * @param out_rights        Receives the rights, NDFS_ACC_* bits.
 * @return NDFS_OK, NDFS_ERR_NULL_PTR, NDFS_ERR_NOT_FOUND (no such file), or NDFS_ERR_OTHER_DIRECTORY (the user is in
 *         another directory and user_name is NULL).
 */
ndfs_error_t ndfs_get_file_access(const ndfs_filesystem_t *fs, const char *path, uint16_t cuser,
                                  const char *user_name, uint8_t directory_index,
                                  uint16_t device_field_13b, uint8_t *out_rights);

/**
 * Set the three dates of a file (packed ND timestamps, see nd_time.h) and persist the change.
 * A date of 0 ("not set") leaves the date the file has.
 * @param path     File path "USER/NAME:TYPE".
 * @param created  Creation date.
 * @param read     Last opened for read.
 * @param written  Last opened for write.
 */
ndfs_error_t ndfs_set_file_dates(ndfs_filesystem_t *fs, const char *path,
                                 uint32_t created, uint32_t read, uint32_t written);

/* Field bits of ndfs_object_update_t.fields: which words ndfs_update_object writes. */
#define NDFS_OBJ_ACCESS            0x0001u /**< access_bits, offset 26 (15 bits). */
#define NDFS_OBJ_FILE_TYPE_FLAGS   0x0002u /**< file_type_flags, offset 28. */
#define NDFS_OBJ_TOTAL_OPEN_COUNT  0x0004u /**< total_open_count, offset 38. */
#define NDFS_OBJ_DATE_CREATED      0x0008u /**< date_created, offset 40. */
#define NDFS_OBJ_LAST_READ         0x0010u /**< last_read_date, offset 44. */
#define NDFS_OBJ_LAST_WRITE        0x0020u /**< last_write_date, offset 48. */
#define NDFS_OBJ_ALL_FIELDS        0x003Fu

/** The object-entry words a host may set on a file; only those named in fields are written. */
typedef struct {
    uint32_t fields;            /**< NDFS_OBJ_* bits. */
    uint16_t access_bits;
    uint16_t file_type_flags;
    uint16_t total_open_count;
    uint32_t date_created;      /**< Packed ND timestamp; 0 is written as 0 ("never"). */
    uint32_t last_read_date;
    uint32_t last_write_date;
} ndfs_object_update_t;

/**
 * Write the named words of a file's object entry and persist the change. Unlike
 * ndfs_set_file_dates, a date of 0 is written. Every other word of the entry is kept.
 * @param path  File path "USER/NAME:TYPE".
 * @return NDFS_OK, NDFS_ERR_NULL_PTR, NDFS_ERR_READ_ONLY, NDFS_ERR_NOT_FOUND, or
 *         NDFS_ERR_INVALID_ARG (a field bit not defined above, or an access word over 15 bits).
 */
ndfs_error_t ndfs_update_object(ndfs_filesystem_t *fs, const char *path,
                                const ndfs_object_update_t *update);

/* ── Bitmap queries ──────────────────────────────────────────────── */

bool ndfs_is_block_used(const ndfs_filesystem_t *fs, uint32_t block_id);

/**
 * True if the image opened with a byte length that was not a whole multiple of
 * NDFS_PAGE_SIZE.  The trailing partial page was dropped and the filesystem was
 * forced read-only.  False for cleanly page-aligned images.
 */
bool ndfs_is_unaligned(const ndfs_filesystem_t *fs);

/**
 * Free pages as DIRECTORY-STATISTICS prints them (PAGES UNUSED): the 0 bits of pages
 * 0 .. capacity-1. Pages of the image past the directory's capacity are not counted.
 */
ndfs_error_t ndfs_get_free_pages(const ndfs_filesystem_t *fs, uint32_t *out);

/**
 * The longest run of free pages among pages 0 .. capacity-1, as DIRECTORY-STATISTICS prints it
 * (MAXIMUM UNUSED CONTIGUOUS AREA ON DIRECTORY).
 */
ndfs_error_t ndfs_get_largest_free_run(const ndfs_filesystem_t *fs, uint32_t *out);

/**
 * The directory's size as DIRECTORY-STATISTICS prints it (OUT OF n PAGES): the capacity the two
 * counts above look at - the Extended Info Block's pages available, clamped to the image, or the
 * whole image when there is no valid Extended Info Block (a floppy).
 */
ndfs_error_t ndfs_get_capacity_pages(const ndfs_filesystem_t *fs, uint32_t *out);

/**
 * Get the number of used pages.
 * @param out  Receives the count of used pages.
 */
ndfs_error_t ndfs_get_used_pages(const ndfs_filesystem_t *fs, uint32_t *out);

/**
 * Pages that could not be read when the image was loaded.
 *
 * All three counts are zero on an intact image. Any of them above zero means
 * the listing is what survived a damaged one: each lost object page took up
 * to 32 file entries with it, each lost user page took up to 32 user names,
 * and a lost bit-file page leaves the pages it covered reading as free.
 * Nothing here says WHICH entries were lost - that cannot be known from the
 * media - only that the picture is incomplete.
 */
typedef struct {
    uint32_t object_pages;
    uint32_t user_pages;
    uint32_t bit_file_pages;
} ndfs_damage_report_t;

/**
 * Read the damage counts of a loaded filesystem.
 * @param out  Receives the counts.
 */
ndfs_error_t ndfs_get_damage_report(const ndfs_filesystem_t *fs,
                                    ndfs_damage_report_t *out);

/* ── Low-level object access ────────────────────────────────────── */

/**
 * Get all active object entries.
 * @param out_entries  Receives malloc'd array of object entries.
 * @param out_count    Receives number of entries.
 */
ndfs_error_t ndfs_get_object_entries(const ndfs_filesystem_t *fs,
                                     ndfs_object_entry_t **out_entries,
                                     size_t *out_count);

/**
 * Get a single object entry by name and user name.
 * @param name       Object name (e.g. "HELLO:DATA" or "HELLO").
 * @param user_name  User name (e.g. "SYSTEM"). May be NULL for any user.
 * @param out_entry  Receives the object entry.
 */
ndfs_error_t ndfs_get_object_entry(const ndfs_filesystem_t *fs,
                                   const char *name,
                                   const char *user_name,
                                   ndfs_object_entry_t *out_entry);

/** Free an object entries array returned by ndfs_get_object_entries(). */
void ndfs_free_object_entries(ndfs_object_entry_t *entries);

/* ── Diagnostics ─────────────────────────────────────────────────── */

/**
 * Basic integrity verification.
 * @param out_ok  Receives true if integrity check passes.
 */
ndfs_error_t ndfs_verify_integrity(const ndfs_filesystem_t *fs, bool *out_ok);

/**
 * Full filesystem check (fsck).
 * Checks bitmap consistency, orphaned blocks, multiply-referenced blocks,
 * user quota accuracy, and structural integrity.
 *
 * @param out_report  Receives a malloc'd detailed report string.
 * @param out_errors  Receives the number of errors found.
 */
ndfs_error_t ndfs_fsck(const ndfs_filesystem_t *fs, char **out_report,
                       int *out_errors);

/** Result of a check: CLEAN (exit code 0), DAMAGED (1: only findings that lose no data, such as
 *  orphan pages, a quota difference or a wrong checksum), FAILED (2: a pointer outside the device,
 *  a block used by two owners, a used page marked free, an unreadable index, an unusable pointer). */
typedef enum {
    NDFS_FSCK_CLEAN   = 0,
    NDFS_FSCK_DAMAGED = 1,
    NDFS_FSCK_FAILED  = 2
} ndfs_fsck_verdict_t;

/** Options of ndfs_fsck_ex(). All false/NULL = the read only check. See docs/FSCK-FIX-PLAN.md. */
typedef struct {
    bool        verbose;      /**< orphan runs, both owners of every cross-link, quota table, machine lines */
    bool        fix;          /**< repairs R1 to R4 (bit file, Extended Info checksum), R7 (1-byte file with no page was empty), R8 (move a file the old ndfs placement put where SINTRAN cannot see it), and R5 with recover_orphans_user */
    bool        dry_run;      /**< with fix: list the repairs, write nothing */
    bool        force;        /**< with fix: the caller has stopped any emulator that has the image entered */
    const char *recover_orphans_user; /**< R5: orphan runs that hold data become files ORPHAN-n:DATA of this user */
} ndfs_fsck_options_t;

/** One finding that belongs to a file or structure. */
typedef struct {
    char     path[96];        /**< USER/NAME:TYPE, "(object file)", "(user file)", "(bit file)" or "(image)" */
    uint32_t page_in_file;    /**< page in the file, 0xFFFFFFFF = the index or sub-index block itself */
    uint32_t block;           /**< the block concerned */
    char     reason[160];
} ndfs_fsck_failure_t;

typedef struct {
    char                *report;      /**< malloc'd text, ends with "IMAGE VERDICT: ..." */
    int                  errors;
    int                  warnings;
    ndfs_fsck_verdict_t  verdict;     /**< of the last check (after the repairs, if any were done) */
    ndfs_fsck_failure_t *failures;    /**< every FAILED finding; a file can appear more than once */
    size_t               n_failures;
    int                  repairs;     /**< repairs done, or listed in a dry run */
    bool                 refused;     /**< fix asked for but not done (no force, or read only) */
    uint8_t             *undo_data;   /**< bytes for --fsck-undo; NULL if nothing was written */
    size_t               undo_size;
} ndfs_fsck_result_t;

/**
 * Full check, with the hard verdict and, on request, the safe repairs.
 * fs is written only when opts->fix is set and opts->dry_run and opts->force say so.
 * Free the result with ndfs_fsck_result_free().
 */
ndfs_error_t ndfs_fsck_ex(ndfs_filesystem_t *fs, const ndfs_fsck_options_t *opts,
                          ndfs_fsck_result_t *out);
void ndfs_fsck_result_free(ndfs_fsck_result_t *r);

/**
 * Put back the pages saved by a repair (result->undo_data). The in-memory structures of fs are
 * stale afterwards: write the image out and open it again.
 * @param out_pages  Receives the number of pages restored (may be NULL).
 */
ndfs_error_t ndfs_fsck_undo(ndfs_filesystem_t *fs, const uint8_t *undo, size_t size,
                            uint32_t *out_pages);

/**
 * Generate a text report about the filesystem.
 * @param out_report  Receives a malloc'd null-terminated string.
 */
ndfs_error_t ndfs_generate_report(const ndfs_filesystem_t *fs, char **out_report);

/** Free a string returned by ndfs_generate_report(). */
void ndfs_free_string(char *str);

/** Get a human-readable description of an error code. */
const char *ndfs_strerror(ndfs_error_t err);

/**
 * Export the current image as a new malloc'd buffer.
 * @param out_data  Receives malloc'd copy of the image.
 * @param out_size  Receives size in bytes.
 */
ndfs_error_t ndfs_to_buffer(const ndfs_filesystem_t *fs,
                            uint8_t **out_data,
                            size_t *out_size);

/* ── XAT (Extended Attribute) support ───────────────────────────── */

/**
 * Get XAT properties for a file.
 * @param path  "USERNAME/FILENAME:TYPE" or "FILENAME:TYPE"
 * @param out   Receives the XAT properties.
 */
ndfs_error_t ndfs_get_file_properties(const ndfs_filesystem_t *fs,
                                      const char *path,
                                      ndfs_xat_properties_t *out);

/* ── Open files: read at any byte ─────────────────────────────────────
 * SINTRAN reads and writes a file at any byte, not only whole. An open file
 * keeps its place in the directory, so a host (sintranx, serving SINTRAN's
 * file calls from a mounted image) reads only the pages it is asked for:
 * contiguous files by page number, indexed files through their index block,
 * sub-indexed files through the sub-index and index blocks. A page that is a
 * hole (pointer 0) reads as zeros. Bytes past BYTES IN FILE are not read. */

typedef struct ndfs_file ndfs_file_t;

/**
 * Open a file for reading at any byte.
 * @param path  "USERNAME/FILENAME:TYPE" or "FILENAME:TYPE", as ndfs_read_file.
 * @param out   Receives the handle; close it with ndfs_file_close().
 * @return NDFS_OK, NDFS_ERR_NOT_FOUND, NDFS_ERR_NULL_PTR, NDFS_ERR_ALLOC, or
 *         NDFS_ERR_CORRUPT when BYTES IN FILE is more than the file's pointer
 *         type can address (512 pages for a contiguous or indexed file). A
 *         contiguous file may claim more bytes than its run holds, as real SINTRAN
 *         allows (lane 2 boot 697); it opens, and ndfs_file_pread names a read past
 *         the run.
 */
ndfs_error_t ndfs_file_open(ndfs_filesystem_t *fs, const char *path, ndfs_file_t **out);

/** BYTES IN FILE of an open file. */
uint32_t ndfs_file_size(const ndfs_file_t *f);

/**
 * Read up to len bytes from offset. *got receives the number read: less than
 * len at the end of the file, 0 at or past it.
 * @return NDFS_OK, NDFS_ERR_NULL_PTR, NDFS_ERR_CORRUPT when an index or data
 *         page cannot be read, or NDFS_ERR_PAST_STORED_PAGES when the read reaches
 *         past the run of a contiguous file whose BYTES IN FILE is longer than the
 *         run (*got then holds the bytes read before that point). What SINTRAN gives
 *         for those bytes is not measured, so none are invented.
 */
ndfs_error_t ndfs_file_pread(ndfs_file_t *f, uint64_t offset, void *buf, size_t len, size_t *got);

/**
 * Write len bytes at offset into an open file, as SINTRAN writes a file at any
 * byte. The pages already there are written in place. A page the write reaches
 * that the file does not have yet (past its end, or a hole) gets a new disk page
 * (and an index block first, for an empty file), charged to the owner, as
 * ndfs_write_file allocates them. BYTES IN FILE grows to the end of the write
 * when that is past it; the write date is set.
 *
 * Not built, and refused, never approximated:
 * - a contiguous file past its reserved pages: NDFS_ERR_NO_SPACE (a contiguous
 *   file never grows, as in ndfs_write_file);
 * - an indexed file past page 511, which would have to become sub-indexed:
 *   NDFS_ERR_OUT_OF_RANGE (how SINTRAN turns a growing file sub-indexed is not
 *   measured).
 * @return NDFS_OK, NDFS_ERR_NULL_PTR, NDFS_ERR_READ_ONLY, NDFS_ERR_NO_SPACE,
 *         NDFS_ERR_OUT_OF_RANGE, NDFS_ERR_CORRUPT or NDFS_ERR_IO.
 */
ndfs_error_t ndfs_file_pwrite(ndfs_file_t *f, uint64_t offset, const void *buf, size_t len);

/**
 * Set BYTES IN FILE of an open file. Pages are neither given nor taken: a
 * larger size reads as zeros where there is no page, and the pages past a
 * smaller size stay the file's (what SINTRAN does with them is not measured).
 * A contiguous file cannot be set past its reserved pages (NDFS_ERR_NO_SPACE).
 */
ndfs_error_t ndfs_file_set_size(ndfs_file_t *f, uint32_t size);

/** Close an open file (NULL is allowed). */
void ndfs_file_close(ndfs_file_t *f);

#ifdef __cplusplus
}
#endif

#endif /* NDFS_FILESYSTEM_H */
