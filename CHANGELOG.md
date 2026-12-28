# Changelog

All notable changes to the NDFS libraries (`ndfs-c`, `ndfs-py`, `ndfs-ts`, `ndtool`).

## Unreleased - 2026-12-28

### Fixed - a contiguous file longer than its run is no longer corrupt (all three ports)

* A contiguous file whose BYTES IN FILE is more than its pages hold was refused as corrupt.
  Real SINTRAN keeps such files (COBOL-500-H00:DSEG on floppy 10177H00-1S: 43 pages, 343997
  bytes; copied and used in lane 2 boot 697). Its claim is now bounded as an indexed file's is
  (512 pages), which keeps the guard of commit 418253b against huge claims. `ndfs_file_open`
  opens it, `ndfs_file_pread` reads its run, and a copy of the run with `ndfs_file_set_size`
  keeps its BYTES IN FILE, as SINTRAN's copy did.
* A read past the run is refused with the new `NDFS_ERR_PAST_STORED_PAGES` (C) /
  `PastStoredPagesError` (Python, TypeScript), also for a whole-file read: what SINTRAN gives
  there is not measured (open item in `docs/NDFS-VALIDATION-PLAN.md`).

## Unreleased - 2026-12-26

### Fixed - a path without a type no longer hits a file that has one (all three ports and ndtool)

* With only `A:TEXT` on the disk, writing `A` replaced the contents of `A:TEXT`, deleting `A` deleted
  it, and making the contiguous file `A` was refused. Now writing, creating and deleting look at the
  name and the type together, and `A` is a file of its own, as in RetroIO. Reading `A` still finds
  `A:TEXT` when there is no `A`.
* `ndtool --put` asks before overwriting only when a file is overwritten, and `edit` in the shell
  writes back to the file it read when the type was left out.

### Fixed - a rename to a name in use is refused (all three ports and ndtool)

* It went through before and left two files with the same name and type, of which only one could be
  reached. C returns `NDFS_ERR_ALREADY_EXISTS`, Python raises `FileExistsError`, TypeScript throws.

## Unreleased - 2026-12-02

### Changed - the date rule of new files (all three ports and ndtool)

* A host date is 30 years back, fixed, in SINTRAN: 2026 is 1996, also for a date from 2013 or
  earlier. A date that would fall before 1982 is 1 January 1982, 00:00:00. 29 February is the 28th
  in a year without one. The 6-bit year runs round after 2013 (host 2043), as SINTRAN's does: 2014
  is stored as 1950. The same rule as ndmonlib, nd100x and RetroIO. It replaces the rule of
  2026-11-07 below; host dates of 2014 to 2043 get the same date from both. Same function names.

### Fixed - `ndtool --put --xat` restores the three dates (C, ndtool)

* The `.xat` file was never read by `--put`: the created and last-write dates were the moment of
  the copy. Now the three dates come from it; a date it does not have stays the moment of the copy.
  New C function `ndfs_set_file_dates`. Python and TypeScript already did it in
  `write_file_with_properties` / `writeFileWithProperties`. The other keys are still not applied by
  ndtool.

### Added - the host times in a sidecar are kept (all three ports)

* `ndfs.host_created` and `ndfs.host_written` (Unix seconds, written by ndmonlib) stay through
  deserialize and serialize. An object entry has no place for them.

## Unreleased - 2026-11-07

### Added - fsck repairs empty files that an older writer stored as 1 byte (C, ndtool)

* Up to 2026-11-04 the writers stored an empty file's length as 0, which reads as 1 byte, on
  every entry of each object page they rewrote. `ndtool --fsck` now warns for each file that
  reads 1 byte but owns no page, and `--fix` (repair R7) stores 0xFFFFFFFF, as SINTRAN does. A
  1-byte file that owns pages is only counted, since it cannot be told from a real one. Details
  and the measurements: `docs/FSCK-FIX-PLAN.md`, "R7". fsck exists only in the C library, so
  Python and TypeScript are unchanged.

### Fixed - new files get a date (all three ports and ndtool)

* A file put on by the libraries had creation date 0, so SINTRAN printed
  `CREATED 00.00.00 ?0, 1950`. The ND date holds the years 1950-2013 only, so today's date
  cannot be stored. Rule chosen by Ronny Hansen: a date before 1950 becomes the same day in
  1950; a date after 2013 keeps its day, month and time and moves back 30 years, again until it
  fits (2026-11-07 becomes 1996-11-07). 29 February becomes 28 February in a year without one.
  C `ndfs_calendar_fit_nd_range` / `ndfs_nd_time_now`, Python `fit_nd_range` / `nd_time_now`,
  TypeScript `fitNdRange` / `ndTimeNow`.
* Which dates, as SINTRAN sets them (measured on nd100x): a written file gets the creation date
  and the last-write date; a contiguous file from `create_contiguous_file` only the creation date,
  as `@CREATE-FILE` does; writing into an existing file sets its last-write date and keeps the
  creation date. A date carried in an XAT sidecar is still applied after the write and wins.
* Checked on the machine: a file put on with `ndtool --put` at 18:12:50 on 2026-11-07 shows
  `CREATED 18.12.50  NOVEMBER 7, 1996` and the same `OPENED FOR WRITE` in `@FILE-STATISTICS`.

### Fixed - an empty file owns no page, as SINTRAN writes one (all three ports and ndtool)

* An empty file written by the libraries used to get one data page and one index block. SINTRAN
  gives it none: measured on nd100x (a copy of `SMD0.IMG`), `@CREATE-FILE E0:SYMB,0`,
  `@COPY-FILE "C0:SYMB",E0:SYMB` and a copy of a tools-made empty file that HAD a page all
  stored 0 pages, file pointer 0, bytes 0xFFFFFFFF and the indexed flag 0x0008, and the free
  page map did not move. The libraries now write that: no page, pointer 0, nothing charged to
  the owner, and overwriting a file with nothing gives all its pages back.
* Checked on the machine: an empty file put on by `ndtool --put` reads in SINTRAN as
  `0 PAGES , 0 BYTES IN FILE`, `@COPY-FILE` reports `SOURCE EMPTY` for it as for its own, and
  `@COPY-FILE NEWEMP:SYMB,RTFIL:DATA` fills it (2 pages, 3202 bytes). fsck shows nothing new.
* Tests: C `test_empty_file_owns_no_page`, Python `test_empty_file_owns_no_page`, TypeScript
  `Empty file > owns no page, as SINTRAN writes one`.
* Empty files already on a pack with a page keep it; both forms read as empty.

## 2026-11-04

### Added - the SINTRAN access commands (all three ports and ndtool)

* `@SET-FRIEND-ACCESS`: change the rights of a friend already on the list, in place (same slot,
  same index). C `ndfs_set_friend_access`, Python `set_friend_access`, TypeScript
  `setFriendAccess`; ndtool `--set-friend-access OWNER:FRIEND:RIGHTS` and shell
  `set-friend-access`. Before this it took a delete and an add.
* `@SET-DEFAULT-FILE-ACCESS`: set the access a user's new files get (user entry offset 40).
  C `ndfs_set_default_file_access` / `ndfs_get_default_file_access`, Python and TypeScript the
  same names; ndtool `--set-default-file-access USER[:PUBLIC,FRIEND,OWN]` and shell
  `set-default-file-access` (USER alone shows it).
* SINTRAN's own access form, `PUBLIC,FRIEND,OWN` with each field `N` or letters `RWACD` and an
  empty field meaning no change (ND-60.128.5): C `ndfs_parse_access_rights` /
  `ndfs_apply_access_triple`, Python `parse_access_rights` / `apply_access_triple`, TypeScript
  `parseAccessRights` / `applyAccessTriple`. ndtool `--set-file-access PUBLIC,FRIEND,OWN PATH` and
  shell `set-file-access` use it; `--chmod` stays.
* Python and TypeScript: `set_file_access` / `setFileAccess` on an existing file (C had it).
* ndtool `-h` and the shell help name the SINTRAN command beside each access and friend command,
  so a search for the SINTRAN name finds it.

### Fixed - rewriting an object page turned empty files into 1-byte files (all three ports)

* SINTRAN stores "bytes in file" as bytes minus one, so an empty file holds 0xFFFFFFFF
  (measured on nd100x `SMD0.IMG`: ten SINTRAN-made entries, among them `(SYSTEM)SINTRAN:DATA`
  and `(SYSTEM)TERMINAL`). The readers already turned 0xFFFFFFFF into 0 (since 41e6a6f), but the
  writers stored 0 bytes as 0, which reads back as 1 byte. Any change that rewrites an object page
  - `--chmod`, `--set-file-access`, put, rm, rename - rewrote every empty file on that page that
  way. Found while checking `--set-file-access` against SINTRAN: one access change on
  `(SYSTEM)MAILBOX:DATA` changed 40 more bytes in ten other entries on the same page.
* The C, Python and TypeScript writers now store `(bytes - 1)` wrapped to 32 bits. A pack
  rewritten by an older version may hold 1-byte files that were empty; nothing here repairs them.
  Tests: `test_empty_file_stored_as_all_ones` (C, Python), "stores an empty file as 0xFFFFFFFF"
  (TypeScript). RetroIO.Storage.Ndfs had the same writer and is fixed the same way.
* Writing an empty file recorded it as 1 byte (`file_size > 0 ? file_size : 1`, there since the
  first version), so it came back out as 1 byte. It is 0 bytes now, as SINTRAN records one it
  creates (`@CREATE-FILE ACCTEST:SYMB,0` stored 0xFFFFFFFF).

### Fixed - a new contiguous file ignored the owner's default access (all three ports)

* SINTRAN gives a new file its owner's default access, indexed and contiguous alike (measured on
  nd100x: with SYSTEM's default set to `N,RW,RWACD`, `@CREATE-FILE ACCTEST:SYMB,0` and
  `@CREATE-FILE ACCCON:DATA,4` both stored 0x007F). Indexed files already did; a contiguous file
  got a fixed 0x03FF. Test: `test_new_files_get_owner_default_access` (C, Python) and the matching
  TypeScript case in `contiguous-files.test.ts`.

### Fixed - the ndtool shell wrote the image before `save`

* The README says the shell changes only its in-memory copy until `save`, and quitting without
  saving throws the changes away. Measured: shell `chmod`, then `quit` answered "no", changed the
  file. Every shell command that runs a `cmd_*` ending in `ndtool_save_image` wrote at once:
  `chmod`, `put`, `useradd`, `userdel`, `quotaadd`, `quotadel`, `passwd`, `release`, `setcpu`,
  `import-segment` (`rm`, `mv`, `friendadd` and `frienddel` were already right). Inside the shell that call now only
  marks the copy as changed; `save` (or yes at `quit`) writes it. The read/write helpers moved to
  `tools/ndtool/image_file.c`, and `tests/test_ndtool_image_file.c` holds the rule.

## 0.0.9 - 2026-10-31

### Fixed - hardening after a build-warning and memory/security review (ndfs-c, ndtool; size check also in ndfs-py and ndfs-ts)

* All three ports: reading a file no longer trusts the size stored in the image. A damaged or
  hostile entry could ask for up to 4 GB. The size is now checked against what the file pointer can
  hold (contiguous: its page count; indexed: 512 pages; sub-indexed: 512 x 512 pages) and a larger
  claim is refused as a corrupt entry. Regression tests in the three damaged-media suites.
* ndfs-c: the four `strncpy` copies that gcc warned about (`-Wstringop-truncation`) and the other
  `strcpy` calls into fixed-size name fields are `snprintf`. The build has no warnings.
* ndfs-c: the filesystem report buffer measures each item before writing it and no longer leaks the
  buffer when `realloc` fails. Digit-only user references use `strtol` instead of `atol`.
* ndtool `edit`: the file name taken from the image is cut down to letters, digits and `. - _`
  before it reaches the editor command line, so a name holding `$(...)` cannot run as a command. The
  temp file is in a private directory made with `mkdtemp` instead of a fixed path in `/tmp`.
* ndtool: numbers on the command line and in the shell (`--pages`, `--quotaadd`, `--quotadel`,
  `--giveobjblocks`, `--takeobjblocks`, `--useradd`, `useradd`, `quotaadd`, `quotadel`) are checked,
  so `-1` is an error and no longer becomes about 4 billion.
* ndtool `--stat`: a numeric user reference of 256 or more no longer matches user 0.
* Not changed on purpose: extract still writes names from the image as they are, including `/` and
  `..`.
* Checked with the C tests under AddressSanitizer + UBSan and under Valgrind: no errors, no leaks.

## Unreleased - 2026-10-29

### Added - SINTRAN CPU number and CPU type on a pack (all three ports and ndtool)

* ndfs-py: `ndfs.sintran_identity` (`read_cpu_identity`, `write_cpu_identity`, `find_symbol`,
  `decode_packed_name`, `find_segment_by_name`, `segment_word_offset`) and `ndfs.sintran_segments`
  (`list_segments`, `find_segment`, `export_segment`, `import_segment`, `collect_segment_names`)
  port the C code behaviour for behaviour; `NdfsFileSystem` gains `release_directory`,
  `read_disk_page`, `write_disk_page` and `total_pages`. Tests mirror the two C test files case for
  case (`tests/test_sintran_identity.py`, `tests/test_sintran_segments.py`).
* ndfs-ts: the same in `sintran-identity.ts` (`readCpuIdentity`, `writeCpuIdentity`, ...) and
  `sintran-segments.ts` (`listSegments`, `findSegment`, `exportSegment`, `importSegment`,
  `collectSegmentNames`); `NdfsFileSystem` gains `releaseDirectory`, `readDiskPage`, `writeDiskPage`
  and `totalPages`. Tests `tests/sintran-identity.test.ts`, `tests/sintran-segments.test.ts`.
* Fixed the same day in all three ports: the segment lister required the `5OK` flag bit before it
  gave a segment its disk page. `5OK` means "loaded in memory" (SEGIN sets it at run time), and a
  segment the RT-loader has just written onto a fresh segment file 1 has it clear while its pages
  are on disk (measured on a booted K pack: entry 101B, FLAG 020000, code at DBLST(1)/ABLPAGE +
  MADR). The bit is still reported, no longer a condition; the synthetic user segment in the tests
  now has the loader's flag word.
* Checked against copies of the K-100 and L2-100 packs: the Python and TypeScript read views match
  `ndtool --cpu-identity` / `--segments` word for word, a pack changed to 21238 with either writer
  reads back as 21238 in ndtool, and the images written by the two ports are byte-identical.
* `ndfs_read_cpu_identity` / `ndfs_write_cpu_identity` (`sintran_identity.h`) and
  `ndtool --cpu-identity`, `--set-cpu NUMBER[:TYPE]`, `--keep-stamp` (shell: `cpuid`, `setcpu`).
  The CPU number is written into `SYSNO` and `FCPUN` and the type into `HWINF+2` of both disk
  copies of the resident data page (segments `S3IDPIT` and `S3SDPIT`), `33CPN` / `33CPU` in
  `SYMBOL-2-LIST:SYMB` are rewritten in place, and the directory's "entered by system N" stamp is
  cleared unless `--keep-stamp`. Word addresses come from the pack's own symbol lists, segment
  numbers from the RT-loader name records in `RTFIL:DATA` (or their copies inside `SEGFIL0`),
  disk pages from the segment table; on SINTRAN K the save copy is found on segment file 4 in
  `SINTRAN:DATA`. Nothing is written unless every target is reachable, and the result is read back.
  Replaces the DMAC session `)CLOAD S3IDPIT ... SYSNO/old new`. Derivation: NDInsight chapter
  `SINTRAN/OS/28-CPU-NUMBER-AND-TYPE-ON-DISK.md`. Python, TypeScript and C# ports: `docs/CPU-IDENTITY-PLAN.md`.
* `ndfs_list_segments` / `ndfs_export_segment` / `ndfs_import_segment` (`sintran_segments.h`) and
  `ndtool --segments`, `--export-segment NAME`, `--import-segment NAME=FILE` (shell: `segments`,
  `export-segment`, `import-segment`). The segment table is read from `SEGFIL0:DATA`, the names from
  the RT-loader records in `RTFIL:DATA`, and the disk page of every segment from the kernel's own
  segment-file tables `DBLST` / `ABLPAGE` / `MASSNO` in the `S3IDPIT` copy, so all five segment files
  are covered, including the absolute save file 4 and files on another disk unit (reported, not
  touched). Export writes `NAME.seg` plus a `.txt` with the load address; import writes a host file
  over a segment's pages with length checks. Checked on K and L packs: `S3IMAGE` = `SEGFIL0` pages
  0-26, `S3SAVE` = `SINTRAN:DATA` pages 0-26 (byte-identical to `S3IMAGE`), `S3SDPIT` at disk page 28.
* Library: `ndfs_get_total_pages`, `ndfs_read_disk_page`, `ndfs_write_disk_page` (raw page access,
  the segment tools need pages, not files) and `ndfs_sintran_find_system_file`.

## Unreleased - 2026-10-21

### Added - ndtool --fsck gives a verdict and can repair (ndfs-c, ndtool only)

* `ndtool --fsck` ends with `IMAGE VERDICT: CLEAN`, `DAMAGED` or `FAILED` and names every failed file with the page and block; a block used twice names both files. The exit code is 0, 1 or 2 (it was 1 for any error); 3 means ndtool could not do what was asked. `-v` adds orphan runs, both owners of each cross-link, the quota table and one line per finding.
* `--fix` (with `-f`; `-n` lists only) repairs a used page marked free (R1), a wrong Extended Info Block checksum (R3) and all-zero orphan pages (R4); `--recover-orphans USER` copies orphan pages that hold data into `USER/ORPHAN-n:DATA` (R5); `--salvage DIR` copies failed files out; `IMAGE.fsck-undo` is written first and `--fsck-undo` puts the pages back. Library: `ndfs_fsck_ex`, `ndfs_fsck_undo`. See `docs/FSCK-FIX-PLAN.md` for what was built and what was not (R2, R6).
* The SCSI last page is decoded (`docs/CREATE-DIRECTORY-ORACLE.md`): the second half is a table of disk areas with a checksum word, and SINTRAN reads it at the last block of the emulator's fixed disk, not at the end of the image. Earlier text that said the image length must be 64656 pages was wrong.

## 2026-10-20

Everything here was measured with real SINTRAN M in the nd100x emulator and is written up in
`docs/CREATE-DIRECTORY-ORACLE.md`, `docs/CREATE-DIRECTORY-PLACEMENT.md` and `docs/NDFS-ALLOCATION-RULES.md`.
`ndfs-c`, `ndfs-py`, `ndfs-ts` and the C# libraries RetroFS.NDFS and RetroIO.Storage.Ndfs give byte-identical images for the
same options (checked with eight cases). The C# libraries follow the same rules; they are in their own repositories.

### Changed - images are made the way SINTRAN `@CREATE-DIRECTORY` makes them

* All three ports - the bit file goes at `9 * floor(floor(capacity / 2) / 9)` (answer 0), at
  `capacity - bit file pages` (answer -1) or at a typed address; it is `ceil(capacity / 16384)` pages and all of
  them are marked used; the pages from the capacity up to the next multiple of 256 are marked used (not past the
  end of the device); the user data page, user index block, object data page and object index block are the first
  four free pages going down from `(BA - 1) OR 15`. Hard disks get an Extended Info Block, floppies none.
  Unreserved Pages = capacity - 1 - bit file pages - 2 - 1 - the SYSTEM quota. The old template numbers (for
  example SMD 75 MB object file at 18684) are gone.
* All three ports - new SCSI 126 MB template (64656 pages with the real last page, which SINTRAN needs), the
  table of 40 SINTRAN disk type names with controller family, drive and layout length
  (`ndfs_disk_type_*`, `find_disk_type`, `findDiskType`), image options for any disk type name, and the real boot
  areas of SMD, Winchester, SCSI and the two floppies with your own boot bytes as an override. Not verified:
  nobody has booted an image made with the boot code.
* `ndtool --create` - `list` prints every disk type with directory size, image size, family, drive and test
  status; `DISC-xx` names; `--bit-file`, `--boot`, `--boot-from`, `--boot-file`. A named type is made at the full
  SINTRAN layout length, which the emulator's disk controllers need.

### Changed - where new pages go (all three ports)

* Index blocks, sub-index blocks, user pages and object pages use SINTRAN's RSBPG rule (first free page going down
  from `(BA - 1) OR 15`, then the neighbouring words). Data pages of indexed files and contiguous files of one page
  use the RSPAG block rule (lowest free page of a 256 page block, then the next block up, down, and so on, starting
  at the block SINTRAN starts in on a cold start). Contiguous files of two pages or more keep the highest free run.
  `BitFile` has `bit_address` and the new `find_free_near`, `find_free_hint`, `cold_start_block`,
  `find_free_data_block` (C: `ndfs_bf_find_free_near`, `_hint`, `_block`).

### Changed - quota

* All three ports - `pages_used` now counts data pages, index and sub-index blocks, and one page for each object data
  page of the user, as SINTRAN does (checked against a real system pack: 6 of 7 users match exactly). Delete refunds
  data and index blocks; the object data page stays charged. A new SYSTEM user starts with 1. `ndfs_fsck` Phase 4
  uses the same count. The reservation grown by a write covers the index blocks and the user's first object page.

### Fixed

* All five libraries - Unreserved Pages in the master block was set to the free page count of the device after
  every write; SINTRAN keeps it as the quota pool (capacity - bit file pages - 4 minus the users' reserved pages).
  It is written again when a user is added, removed or gets a new quota. See `docs/NDFS-ALLOCATION-RULES.md` section 7a.
* All three ports - the bit file size was taken from the length of the image. SINTRAN takes it from the declared
  capacity; on a device longer than the capacity (for example DISC-288MB-F, 153576 pages for 140391) the library
  read one page too many and `write_bit_file` could overwrite the page after the bit file. fsck called that page
  "referenced but marked free".
* `ndfs-ts` - the allocation window was never narrowed to the declared capacity.
* `ndfs-py` - the image creator wrote the default file access of new users at offset 38 instead of 40.
* Test fixtures in `ndfs-py` and `ndfs-ts` marked pages 0 to 11 in the old byte order and relied on the allocator never
  reaching them.

## 0.0.8 - 2026-10-15

### Fixed - an empty sub-index entry is 512 holes, not a skip

* `ndfs-c` / `ndfs-py` / `ndfs-ts` - an empty entry in a sub-index block now
  counts as 512 sparse pages, so the pages after it are read at their own
  place instead of being shifted down.

### Fixed - bytes-in-file, image creator, access bits

* All three ports - Bytes-in-file is stored as size-1 and is now wrapped to
  32 bits, so a stored 0xFFFFFFFF reads as 0 bytes, not 4294967296.
* `ndfs-ts` - the image creator wrote defaultFileAccess to the wrong offset.
* `ndfs-c` / `ndfs-py` / `ndfs-ts` - an access_bits override for writes to
  distribution media.

### Changed

* All three ports, `LICENSE` and the source headers: HackerCorp Labs renamed
  to RetroCore Labs.

## 0.0.7 - 2026-08-23

### Fixed - one unreadable page hid every file on the floppy

0.0.6 stopped a damaged user file from taking the listing down. The same thing
was still true one level lower: a single page that could not be read anywhere
in the object file, or in the bit file, failed the whole load. A lost page must
cost only what was written on that page.

* `ndfs-ts` / `ndfs-py` - an object-file DATA page that cannot be read now
  skips its own 32 entries and carries on, and the slots are still counted so
  every entry after it keeps the object index it has on the media. An index
  page under a sub-index is skipped the same way. A user-file data page is
  skipped per page instead of abandoning the whole user file, so users named
  by the pages that do read survive. Bit-file pages that cannot be read leave
  their own pages reading as free instead of failing the load.
* `ndfs-c` - already skipped all four; it now counts them like the other two.

The top-level object-file index page is deliberately still fatal in all three:
if that page is gone there is nothing left to name the files.

### Added - `getDamageReport()` / `get_damage_report()` / `ndfs_get_damage_report()`

Three counts - object pages, user pages, bit-file pages - all zero on an intact
image. Above zero the listing is what survived a damaged floppy, and a caller
that publishes the listing can say so. Nothing says WHICH entries were lost;
that cannot be known from the media.

### Tests

`ndfs-ts/tests/damaged-media.test.ts`, `ndfs-py/tests/test_damaged_media.py`
and `ndfs-c/tests/test_damaged_media.c` - the same 8 cases, same names, same
numbers in all three. A 360 KB floppy is built with 40 files (32 on the first
object data page, 8 on the second) and a pointer is aimed at a page outside the
image, which is how the failure reaches the loader on real media.

Measured over an archive of 1102 floppies: 13 images that reported nothing now
parse. That is not the same as 13 readable disks - the confirmation that a
listing is real belongs to the caller, and only two of the 13 have one.

## 0.0.6 - 2026-08-18

### Fixed - a damaged user file hid the whole file listing

All three ports loaded the object file only after the user file had been read,
so a user index page that could not be read took the listing down with it. The
object file does not depend on the user file, and it is what names every file
on the disk.

* `ndfs-ts` - `loadStructures()` nested the object-file load inside the
  user-file branch, and `readPage()` throwing on a damaged page threw out of
  the constructor. The user file is now read on its own, its failure caught,
  and the object file loaded either way.
* `ndfs-py` - `_load_structures()` had the same nesting; same fix.
* `ndfs-c` - `load_structures()` returned `NDFS_ERR_CORRUPT` when the user
  index page could not be read, so the whole image failed to load. It now
  carries on with no user names.

Objects keep their user index when no name can be resolved; nothing else is
lost.

Seen on a 154 page SINTRAN floppy (directory `N-10-102-I`) whose master block
and object file are intact and whose page 151, the user index, holds an object
entry page left from an older backup. The parse failed with "Block 268453449
out of range" and reported nothing; it now lists `MACM-1718K:BPUN` and
`SINTRAN-I:DATA`.

### Fixed - three write-path bugs found installing the COSMOS TCP/IP kit

* **Sparse holes must be declared, never inferred from an all-zero page.**
  The old writers turned any full page of zeros into a hole; that is
  invisible on read-back through this library, but SINTRAN's READ-BI and
  READ-PROGFILE refuse a hole with `NO SUCH PAGE` / `ERROR IN ACCESSING
  INPUT FILE`. Measured 2026-08-18 on a SINTRAN III VSX-K pack:
  `(TCP-IP)TCP-SER-B1..B3-B05:BPUN` arrived with 48/62/53 invented holes and
  failed to load; bank 0, which has no zero pages, loaded fine. Every write
  path now allocates every logical page for real; a new
  `ndfs_write_file_holes` (C) / `holes=` (Python) / `holePages` (TS)
  parameter lets a caller restore holes explicitly recorded in an XAT
  sidecar's `ndfs.holes` key, the only legitimate source of a hole.
* **A new file now inherits the owning user's default file access**
  (`@SET-DEFAULT-FILE-ACCESS`) instead of a flat owner-and-friends-only
  default. The flat default left files unreadable by SYSTEM, which is
  neither owner nor friend of an ordinary user, so a `:BPUN` written into a
  user's area could not be read by the RT-LOADER meant to load it.
* **Object lookup (Python/TS) now matches by TYPE, not just NAME.**
  `NAME:TYPE` is a SINTRAN file's real identity — two files commonly share a
  name and differ only in type, e.g. `(TCP-IP)SKP-C00:DEFS`/`:IMPT`/`:INTL`.
  Matching on name alone made a write to `AAA:MODE` silently overwrite an
  existing `AAA:LIST`'s data while leaving its type as `LIST`. Measured
  2026-08-19 installing the same kit: `TCP-IP-LO-D02:MODE` and
  `TCP-START-D02:MODE` were both lost this way. `ndfs-c`'s object lookup
  already matched on type, so `ndfs-c` needed no change for this one.

Declaring every page real exposed an O(n²) allocation-scan cost in
`ndfs-py`'s bit file (each allocation rescanned the bitmap from the top, and
the used-page count was recomputed by a full walk on every quota check).
`ndfs-py` now caches a scan cursor and a running used-page count.
`ndfs-c` and `ndfs-ts` have the same rescan cost, not yet optimized — their
30,000-file stress test takes ~9 minutes and ~3 minutes respectively but
still passes.

## 0.0.5 — 2026-08-02

**Upgrade strongly recommended. Earlier versions can corrupt genuine SINTRAN packs on write.**

### Fixed — allocation bitmap was byte-swapped (data corruption)

The bit file is an array of **16-bit words**: page `N` is bit `N%16` of word `N/16`, counting
from the LSB. Every earlier version addressed it as byte `N/8`, bit `N%8`, which on a
big-endian image swaps the two bytes of every word.

Consequence: the free-page search could return pages SINTRAN had already allocated, so
**writing to a real pack could overwrite live file data**. Reading was unaffected in practice,
which is why `list` and `extract` always looked correct.

Authority: `ND-30.003.007 EN SINTRAN III System Supervisor`, appendix F.2 —
`PAGE = BLOCK*400B + WORD*20B + BIT`, where `20B` is 16 decimal (identical formula in the
Norwegian edition `ND-30.003.7 NO`); and SINTRAN's own allocator, which forms the word index
with `SHA ZIN SHR 4` (page/16) at `TPAGF` 51043B.

Measured on three genuine ND media — pages that demonstrably hold file data yet were reported
FREE:

| Image | old | new |
|---|---|---|
| `BIGDISK0-L.IMG` (75 MB pack) | 32 | **0** |
| `210319H02-XX-01D.img` (floppy) | 4 | **0** |
| `Nd-210523I01-XX-01D.img` (floppy) | 3 | **0** |

### Fixed — bitmap truncated on devices not a multiple of 16 pages

The bitmap is now rounded up to a whole 16-bit word. `ceil(pages/8)` alone leaves the final
word half present: a 616-page ND floppy silently lost pages 608-615.

### Fixed — file numbers wrong for a relocated overflow object block

SINTRAN relocates a user's overflow object block when another user needs that index-block
group. The logical block is therefore the **ordinal rank** of the group among the groups that
user occupies, not the physical group number. On a captured 201-user pack the old formula
numbered one user's files 0..255 then **1024..1067**, where SINTRAN reports **256..299**.

Because the rank depends on the user's whole set of groups, file numbering is no longer a pure
function of `(position, user)` — it is applied as a post-load pass.

### Changed — overflow blocks no longer refuse on a "collision"

An earlier guard refused to grow a user into a block whose group belonged to another user.
SINTRAN does not refuse: it **skips** to a free group, and relocates later if the home owner
needs it. These libraries now skip too, and additionally never place a block in an existing
user's home group, so they cannot produce a layout SINTRAN would have to rearrange.

Note also that the "multi-user" and "multi-block" placements were never rival models:
`(U//64)*512 + (U%64)*8` is identically `8U`.

### Added — regression tests that could actually have caught the above

The previous suites round-tripped through this library: written with convention X, read back
with convention X, which passes for any self-consistent convention including a wrong one. The
one check against real data was a **popcount** comparison, and popcount is invariant under
byte-swapping — it could not have failed even in principle.

The new tests are deliberately **asymmetric**, checked against artefacts this project did not
produce:

- ND's own worked example from appendix F.2 (the `313B` bit-file word)
- the `PAGE = BLOCK*400B + WORD*20B + BIT` formula, and explicit byte-position assertions
- the invariant that no page holding real file data may read as free, on genuine ND media
- `testdata/BIGDISK0-K-201users.img.gz` — a real SINTRAN III K pack captured with 201 users
  and a thrice-relocated overflow block, which no synthetic image can reproduce

Each was verified to **fail** against the pre-0.0.5 code.

### Test counts

TypeScript 396, Python 475, C 261.

## 0.0.4 and earlier

See git history. **Do not use for writing to genuine SINTRAN media** — see the bitmap defect
above.
