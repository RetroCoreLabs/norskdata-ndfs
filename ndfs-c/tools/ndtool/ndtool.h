/**
 * ndtool: CLI tool for working with NDFS disk images.
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef NDTOOL_H
#define NDTOOL_H

#include <ndfs/ndfs.h>
#include <stdbool.h>

#define NDTOOL_VERSION "0.0.9"

/* Policy when a target file already exists (import into image, or extract to
 * host). Default is DENY: skip the file and keep going. */
typedef enum {
    NDTOOL_ON_EXIST_DENY = 0,   /* skip existing targets (safe default) */
    NDTOOL_ON_EXIST_OVERWRITE,  /* replace existing targets (--overwrite/-f) */
    NDTOOL_ON_EXIST_PROMPT      /* ask per file (-i), falls back to deny w/o TTY */
} ndtool_on_exist_t;

typedef struct {
    const char *image_path;
    ndfs_filesystem_t *fs;
    bool verbose;
    bool lowercase;
    bool do_parity;     /* strip on extract, set on put */
    bool dry_run;
    bool force;
    bool with_dirs;     /* -d flag */
    const char *output_dir;
    const char *filter_user;  /* -u USER filter */
    const char *filter_file;  /* -F FILE/glob filter (wildcards on extract) */
    const char *dest_user;    /* --dest USER: destination for multi-file --put */
    const char *create_bit_file;  /* --bit-file ANSWER: SINTRAN prompt answer, 0 / -1 / octal address */
    const char *create_boot;      /* --boot none|auto|smd|winchester|scsi|floppy360|floppy616 */
    const char *create_boot_from; /* --boot-from IMAGE: copy bytes 0..1999 of this image */
    const char *create_boot_file; /* --boot-file FILE: boot area bytes from this file */
    ndtool_on_exist_t on_exist; /* collision policy for existing targets */
    bool modified;
    /* Shell: commands change only the in-memory copy; `save` writes the file.
     * See image_file.c. */
    bool in_shell;
    bool shell_unsaved;  /* a command changed the copy since the last save */
    bool use_xat;       /* --xat: write/read .xat sidecar files */
    const char *editor;     /* custom editor command, NULL = auto-detect */
} ndtool_ctx_t;

/* Helper: convert NDFS name to host filename (: -> ., optional lowercase) */
/* Parse an unsigned decimal number. Returns false for empty text, a sign, trailing
 * characters or a value that does not fit in 32 bits; *out is then untouched. */
bool ndtool_parse_u32(const char *text, uint32_t *out);
void ndtool_to_host_name(const char *ndfs_name, char *out, size_t out_len, bool lowercase);

/* Helper: convert host filename to NDFS name (. -> :, uppercase) */
void ndtool_to_ndfs_name(const char *host_name, char *out, size_t out_len);

/* Helper: read entire local file into malloc'd buffer */
uint8_t *ndtool_read_local_file(const char *path, size_t *out_size);

/* Set the three dates of NDFS_PATH from LOCAL_PATH.xat, when there is one (--put --xat). A date
 * the .xat file does not have stays the moment of the copy. Returns 0, or -1 on error. */
int ndtool_apply_xat(ndtool_ctx_t *ctx, const char *local_path, const char *ndfs_path);

/* Helper: write buffer to local file */
int ndtool_write_local_file(const char *path, const uint8_t *data, size_t size);

/* Write the image file now (the shell's `save`). */
int ndtool_write_image(ndtool_ctx_t *ctx);

/* Helper: save modified image back to disk */
int ndtool_save_image(ndtool_ctx_t *ctx);

/* Print "ndtool <version> (built <date> <time>)". */
void ndtool_print_version(void);

/* Helper: true if the string contains a '*' or '?' wildcard. */
bool ndtool_has_wildcard(const char *s);

/* Decide whether to write a target that already exists, per ctx->on_exist.
 * Prints a skip/overwrite notice. 'what' describes the target for messages
 * (e.g. the destination path). Returns true to proceed, false to skip. */
bool ndtool_confirm_overwrite(ndtool_ctx_t *ctx, const char *what, bool exists);

/* Commands */
int cmd_list(ndtool_ctx_t *ctx);
int cmd_users(ndtool_ctx_t *ctx);
int cmd_info(ndtool_ctx_t *ctx);
int cmd_extract(ndtool_ctx_t *ctx);
int cmd_put(ndtool_ctx_t *ctx, const char *local_path, const char *ndfs_path);
int cmd_delete(ndtool_ctx_t *ctx, const char *ndfs_path);
int cmd_useradd(ndtool_ctx_t *ctx, const char *name, uint32_t quota);
int cmd_userdel(ndtool_ctx_t *ctx, const char *name);
int cmd_addquota(ndtool_ctx_t *ctx, const char *name, uint32_t pages);

/* Object blocks: files per user. A user holds 256 files per object block, one
 * by default and up to 16 (4096 files). See docs/NDFS-OBJECT-BLOCKS-SPEC.md. */

/** Report a user's object-block position: files held, ceiling, room to grant. */
int cmd_objblocks(ndtool_ctx_t *ctx, const char *name);

/** Grant a user COUNT more object blocks - the @GIVE-OBJECT-BLOCKS equivalent. */
int cmd_giveobjblocks(ndtool_ctx_t *ctx, const char *name, uint32_t count);

/** Lower a user's object-block maximum. No SINTRAN equivalent; undoes a grant. */
int cmd_takeobjblocks(ndtool_ctx_t *ctx, const char *name, uint32_t count);
int cmd_remquota(ndtool_ctx_t *ctx, const char *name, uint32_t pages);
int cmd_passwd(ndtool_ctx_t *ctx, const char *name);
int cmd_release(ndtool_ctx_t *ctx);
/* SINTRAN CPU number / CPU type on a system pack (sintran_identity.h). */
int cmd_cpu_identity(ndtool_ctx_t *ctx);
int cmd_set_cpu(ndtool_ctx_t *ctx, const char *spec, bool keep_stamp);
/* SINTRAN segments (sintran_segments.h): list, export to a host file, import from one. */
int cmd_segments(ndtool_ctx_t *ctx);
int cmd_export_segment(ndtool_ctx_t *ctx, const char *which);
int cmd_import_segment(ndtool_ctx_t *ctx, const char *spec);
/* Friend commands. add/del take "OWNER:FRIEND[:RWACD]" / "OWNER:FRIEND";
 * list takes a user name or index. */
int cmd_friend_add(ndtool_ctx_t *ctx, const char *arg);
int cmd_friend_del(ndtool_ctx_t *ctx, const char *arg);
int cmd_friend_list(ndtool_ctx_t *ctx, const char *user_ref);
int cmd_create(ndtool_ctx_t *ctx, const char *template_name, uint32_t custom_pages, const char *dir_name);
int cmd_shell(ndtool_ctx_t *ctx);
int cmd_stat(ndtool_ctx_t *ctx, const char *path, bool verbose);
int cmd_chmod(ndtool_ctx_t *ctx, const char *spec, const char *path);
/* @SET-FILE-ACCESS: ACCESS = "PUBLIC,FRIEND,OWN" in SINTRAN's own form. */
int cmd_set_file_access(ndtool_ctx_t *ctx, const char *access, const char *path);
/* @SET-FRIEND-ACCESS: OWNER:FRIEND:RIGHTS. */
int cmd_set_friend_access(ndtool_ctx_t *ctx, const char *arg);
/* @SET-DEFAULT-FILE-ACCESS: USER:PUBLIC,FRIEND,OWN (a USER alone shows it). */
int cmd_set_default_access(ndtool_ctx_t *ctx, const char *arg);

/* --fsck: check, optional safe repairs, salvage. Returns the exit code (0 CLEAN, 1 DAMAGED, 2 FAILED, 3 tool error). */
int cmd_fsck(ndtool_ctx_t *ctx, bool fix, const char *recover_user, const char *salvage_dir);
/* --fsck-undo: put back the pages saved in IMAGE.fsck-undo. */
int cmd_fsck_undo(ndtool_ctx_t *ctx);

/* stat/chmod helpers (also used by the access-edit command) */
void ndtool_format_nd_date(uint32_t v, char *out, size_t len);
void ndtool_access_tier_str(uint16_t access_bits, unsigned shift, char *out, size_t len);

#endif /* NDTOOL_H */
