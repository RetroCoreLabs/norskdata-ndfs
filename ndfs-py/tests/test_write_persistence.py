"""
Tests for write persistence -- export/reimport round-trips.

SPDX-License-Identifier: MIT
Copyright (c) 1985-2026 Ronny Hansen
RetroCore Labs - https://github.com/RetroCoreLabs
"""
import pytest

from ndfs.filesystem import NdfsFileSystem
from ndfs.constants import NDFS_PAGE_SIZE, MASTER_BLOCK_OFFSET, EXTENDED_INFO_OFFSET
from ndfs.endian import read_uint32_be, write_uint32_be
from ndfs.types import ImageTemplate, ImageCreationOptions


def _make_fs(pages=4000):
    opts = ImageCreationOptions(
        template=ImageTemplate.Custom,
        directory_name="PERSIST",
        custom_pages=pages,
    )
    return NdfsFileSystem.create_image(opts)


class TestFileRoundTrip:
    def test_single_file_survives_export(self):
        ndfs1 = _make_fs()
        ndfs1.write_file("SYSTEM/PERSIST:DATA", b"persistent data")

        exported = ndfs1.to_buffer()
        ndfs2 = NdfsFileSystem(exported)

        content = ndfs2.read_file("SYSTEM/PERSIST:DATA")
        assert content == b"persistent data"

    def test_multiple_files_survive_export(self):
        ndfs1 = _make_fs()
        for i in range(5):
            ndfs1.write_file(f"SYSTEM/FILE{i}:DATA", f"content {i}".encode())

        exported = ndfs1.to_buffer()
        ndfs2 = NdfsFileSystem(exported)

        for i in range(5):
            content = ndfs2.read_file(f"SYSTEM/FILE{i}:DATA")
            assert content == f"content {i}".encode()

    def test_large_file_survives_export(self):
        ndfs1 = _make_fs()
        data = bytearray(5000)
        for i in range(len(data)):
            data[i] = i & 0xFF
        ndfs1.write_file("SYSTEM/BIGFILE:DATA", data)

        exported = ndfs1.to_buffer()
        ndfs2 = NdfsFileSystem(exported)

        content = ndfs2.read_file("SYSTEM/BIGFILE:DATA")
        assert len(content) == 5000
        for i in range(len(data)):
            assert content[i] == data[i]


class TestUserRoundTrip:
    def test_added_user_survives_export(self):
        ndfs1 = _make_fs()
        ndfs1.add_user("NEWUSER", 500)

        exported = ndfs1.to_buffer()
        ndfs2 = NdfsFileSystem(exported)

        users = ndfs2.get_users()
        assert len(users) == 2
        names = []
        for i in range(len(users)):
            names.append(users[i].user_name)
        assert "SYSTEM" in names
        assert "NEWUSER" in names

    def test_user_quota_survives_export(self):
        ndfs1 = _make_fs()
        # The whole unreserved pool: SINTRAN refuses more (GIVE-USER-SPACE error 54B).
        quota = ndfs1.get_user(0).pages_reserved + ndfs1.get_master_block().unreserved_pages
        assert ndfs1.update_user_quota(0, quota)

        exported = ndfs1.to_buffer()
        ndfs2 = NdfsFileSystem(exported)

        user = ndfs2.get_user(0)
        assert user.pages_reserved == quota


class TestDeletionRoundTrip:
    def test_deletion_persists_after_export(self):
        ndfs1 = _make_fs()
        ndfs1.write_file("SYSTEM/A:DATA", b"aaa")
        ndfs1.write_file("SYSTEM/B:DATA", b"bbb")
        ndfs1.delete_file("SYSTEM/A:DATA")

        exported = ndfs1.to_buffer()
        ndfs2 = NdfsFileSystem(exported)

        assert ndfs2.file_exists("SYSTEM/A:DATA") is False
        assert ndfs2.file_exists("SYSTEM/B:DATA") is True
        assert ndfs2.read_file("SYSTEM/B:DATA") == b"bbb"

    def test_free_pages_persist_after_export(self):
        ndfs1 = _make_fs()
        free_initial = ndfs1.get_free_pages()

        ndfs1.write_file("SYSTEM/TEMP:DATA", b"temporary")
        ndfs1.delete_file("SYSTEM/TEMP:DATA")

        exported = ndfs1.to_buffer()
        ndfs2 = NdfsFileSystem(exported)

        # One page more than before: the file was the user's only one, so its object page is now empty and
        # SINTRAN gives it back (WOBJE 056215B-056250B; lane 2 OBG7 -> OBG9, nd-lang row 29). Same as ndfs-c 983534e9.
        assert ndfs2.get_free_pages() == free_initial + 1


class TestDirectoryNamePersists:
    def test_directory_name_survives_export(self):
        ndfs1 = _make_fs()
        exported = ndfs1.to_buffer()
        ndfs2 = NdfsFileSystem(exported)
        assert ndfs2.get_directory_name() == "PERSIST"


class TestOverwriteRoundTrip:
    def test_overwritten_file_persists(self):
        ndfs1 = _make_fs()
        ndfs1.write_file("SYSTEM/FILE:DATA", b"version 1")
        ndfs1.write_file("SYSTEM/FILE:DATA", b"version 2")

        exported = ndfs1.to_buffer()
        ndfs2 = NdfsFileSystem(exported)

        content = ndfs2.read_file("SYSTEM/FILE:DATA")
        assert content == b"version 2"


def test_new_file_version_self_ref():
    """New files get a self-referential version chain and [user|slot] index."""
    fs = _make_fs()
    fs.write_file("SYSTEM/A:TEXT", b"\x01\x02\x03")
    fs.write_file("SYSTEM/B:TEXT", b"\x04\x05\x06")
    for e in fs.get_object_entries():
        assert e.next_version == e.disk_object_index
        assert e.prev_version == e.disk_object_index
        assert ((e.disk_object_index >> 8) & 0xFF) == e.user_index


def test_deleted_file_stays_deleted_after_reload():
    """A deleted file must not reappear after export + re-open."""
    fs = _make_fs()
    fs.write_file("SYSTEM/A:TEXT", b"\x01")
    fs.write_file("SYSTEM/B:TEXT", b"\x02")
    fs.delete_file("SYSTEM/A:TEXT")
    fs2 = NdfsFileSystem(fs.to_buffer())
    assert fs2.file_exists("SYSTEM/A:TEXT") is False
    assert fs2.file_exists("SYSTEM/B:TEXT") is True


def test_new_file_lands_in_owning_user_region():
    """A file created for a non-SYSTEM user gets an object index inside that
    user's region (high byte == user index), so SINTRAN places it correctly."""
    fs = _make_fs()
    fs.add_user("GUEST", 200)
    fs.write_file("GUEST/HELLO:TEXT", b"\x01\x02")
    e = next(o for o in fs.get_object_entries()
             if o.object_name == "HELLO" and o.user_name == "GUEST")
    assert e.user_index != 0
    assert ((e.disk_object_index >> 8) & 0xFF) == e.user_index
    assert e.user_index * 256 <= e.object_index < (e.user_index + 1) * 256
    assert e.next_version == e.disk_object_index
    # survives a round-trip
    fs2 = NdfsFileSystem(fs.to_buffer())
    e2 = next(o for o in fs2.get_object_entries()
              if o.object_name == "HELLO" and o.user_name == "GUEST")
    assert ((e2.disk_object_index >> 8) & 0xFF) == e2.user_index


def test_delete_sole_file_on_page_clears_it():
    """Deleting the only file on an object page must zero that page, else the
    stale entry's in-use bit survives and the file reappears on reload."""
    fs = _make_fs()
    fs.write_file("SYSTEM/ONLY:DATA", b"x")
    fs.delete_file("SYSTEM/ONLY:DATA")
    fs2 = NdfsFileSystem(fs.to_buffer())
    assert fs2.file_exists("SYSTEM/ONLY:DATA") is False
    assert len(fs2.get_object_entries()) == 0


def test_friends_add_list_remove():
    """Friend add/list/remove + persistence + error cases."""
    import pytest
    fs = _make_fs()
    fs.add_user("ALICE", 100)
    fs.add_user("BOB", 100)

    fs.add_friend("ALICE", "BOB", "RW")
    fr = fs.list_friends("ALICE")
    assert len(fr) == 1
    assert fr[0].name == "BOB"
    assert fr[0].perms == "RW---"

    # Already a friend -> error.
    with pytest.raises(ValueError):
        fs.add_friend("ALICE", "BOB", "R")
    # Unknown friend name -> error.
    with pytest.raises(KeyError):
        fs.add_friend("ALICE", "NOBODY", "R")

    # Survives export + reload.
    fs2 = NdfsFileSystem(fs.to_buffer())
    fr2 = fs2.list_friends("ALICE")
    assert len(fr2) == 1 and fr2[0].name == "BOB"

    # Remove.
    fs.remove_friend("ALICE", "BOB")
    assert fs.list_friends("ALICE") == []
    with pytest.raises(KeyError):
        fs.remove_friend("ALICE", "BOB")


def test_set_friend_access():
    """@SET-FRIEND-ACCESS: change an existing friend's rights in place."""
    import pytest
    fs = _make_fs()
    for u in ("ALICE", "BOB", "CAROL"):
        fs.add_user(u, 100)
    fs.add_friend("ALICE", "BOB", "RWA")
    fs.add_friend("ALICE", "CAROL", "R")

    # The manual's example: @SET-FRIEND-ACCESS BUDDY,W
    fs.set_friend_access("ALICE", "BOB", "W")
    fr = fs.list_friends("ALICE")
    assert [(f.name, f.perms) for f in fr] == [("BOB", "-W---"), ("CAROL", "R----")]

    # "N" keeps BOB on the list with no rights; "" is no change.
    fs.set_friend_access("ALICE", "BOB", "N")
    fs.set_friend_access("ALICE", "CAROL", "")
    fr = fs.list_friends("ALICE")
    assert [(f.name, f.perms) for f in fr] == [("BOB", "-----"), ("CAROL", "R----")]

    with pytest.raises(KeyError):
        fs.set_friend_access("BOB", "ALICE", "R")     # not a friend
    with pytest.raises(KeyError):
        fs.set_friend_access("NOBODY", "BOB", "R")    # no such owner
    for bad in ("RX", "NR"):
        with pytest.raises(ValueError):
            fs.set_friend_access("ALICE", "BOB", bad)

    fs.set_friend_access("ALICE", "BOB", "rwacd")
    fs2 = NdfsFileSystem(fs.to_buffer())
    assert fs2.list_friends("ALICE")[0].perms == "RWACD"


def test_set_file_access():
    """@SET-FILE-ACCESS on an existing file, built from SINTRAN's form."""
    import pytest
    from ndfs.access_permissions import apply_access_triple
    fs = _make_fs()
    fs.add_user("ALICE", 100)
    fs.write_file("ALICE/F-1:DATA", b"X")
    before = fs.get_object_entry("F-1", "ALICE", "DATA").access_bits
    fs.set_file_access("ALICE/F-1:DATA", apply_access_triple(before, "N,N,RWACD"))
    assert fs.get_object_entry("F-1", "ALICE", "DATA").access_bits == 0x001F
    fs2 = NdfsFileSystem(fs.to_buffer())
    assert fs2.get_object_entry("F-1", "ALICE", "DATA").access_bits == 0x001F
    with pytest.raises(KeyError):
        fs.set_file_access("ALICE/NONE:DATA", 0)


def test_set_default_file_access():
    """@SET-DEFAULT-FILE-ACCESS: the user's default, and that it persists."""
    import pytest
    from ndfs.access_permissions import apply_access_triple
    fs = _make_fs()
    fs.add_user("ALICE", 100)
    bits = apply_access_triple(fs.get_default_file_access("ALICE"), "N,RWA,RWACD")
    fs.set_default_file_access("ALICE", bits)
    assert fs.get_default_file_access("ALICE") == 0x00FF
    fs2 = NdfsFileSystem(fs.to_buffer())
    assert fs2.get_default_file_access("ALICE") == 0x00FF
    with pytest.raises(KeyError):
        fs.set_default_file_access("NOBODY", 0)
    with pytest.raises(KeyError):
        fs.get_default_file_access("NOBODY")


def _raw_unreserved_pages(ndfs: NdfsFileSystem) -> int:
    """Read the on-disk "Unreserved Pages" master-block field directly from
    raw page-0 bytes, bypassing the filesystem API's parsed MasterBlock."""
    buf = ndfs.to_buffer()
    page0 = buf[:NDFS_PAGE_SIZE]
    return read_uint32_be(page0, MASTER_BLOCK_OFFSET + 0x1C)


def _raw_ext_checksum_bytes(ndfs: NdfsFileSystem) -> bytes:
    """Read the 2-byte Extended Info Block checksum directly from raw page-0
    bytes at offset EXTENDED_INFO_OFFSET (0x07D0) -- a structure unrelated to
    the master block that must never be touched by _persist_master_block."""
    buf = ndfs.to_buffer()
    page0 = buf[:NDFS_PAGE_SIZE]
    return bytes(page0[EXTENDED_INFO_OFFSET:EXTENDED_INFO_OFFSET + 2])


class TestMasterBlockUnreservedPagesSync:
    """The master block's "Unreserved Pages" field (page 0, offset MASTER_BLOCK_OFFSET+0x1C) is the pool
    for user quotas, not a free page count. SINTRAN keeps it as capacity - bit file pages - 4 minus the sum
    of the users' reserved pages (measured, docs/NDFS-ALLOCATION-RULES.md section 7a). Files do not change
    it; giving, changing and taking away quota does."""

    def test_fresh_image_value(self):
        fs = _make_fs(2000)
        # 2000 - 1 bit file page - 4 = 1995, SYSTEM holds the default quota of 500
        assert _raw_unreserved_pages(fs) == 1995 - 1000

    def test_files_do_not_change_the_pool(self):
        fs = _make_fs(2000)
        base = _raw_unreserved_pages(fs)
        fs.write_file("SYSTEM/A:DATA", b"hello world")
        assert _raw_unreserved_pages(fs) == base
        fs.delete_file("SYSTEM/A:DATA")
        assert _raw_unreserved_pages(fs) == base

    def test_quota_changes_move_the_pool(self):
        fs = _make_fs(2000)
        base = _raw_unreserved_pages(fs)
        assert fs.add_user("ALPHA", 100)
        assert _raw_unreserved_pages(fs) == base - 100
        index = next(u.user_index for u in fs.get_users() if u.user_name == "ALPHA")
        assert fs.update_user_quota(index, 300)
        assert _raw_unreserved_pages(fs) == base - 300
        assert fs.update_user_quota(index, 50)
        assert _raw_unreserved_pages(fs) == base - 50
        assert fs.remove_user(index)
        assert _raw_unreserved_pages(fs) == base

    def test_extended_info_checksum_untouched_by_mutations(self):
        """The Extended Info Block checksum at raw offset 0x07D0 is a
        separate structure from the master block and must stay
        byte-identical across create/delete mutations."""
        fs = _make_fs()
        checksum_before = _raw_ext_checksum_bytes(fs)

        fs.write_file("SYSTEM/A:DATA", b"one")
        fs.write_file("SYSTEM/B:DATA", b"two")
        fs.delete_file("SYSTEM/A:DATA")

        checksum_after = _raw_ext_checksum_bytes(fs)
        assert checksum_after == checksum_before


def test_surgical_write_preserves_empty_type():
    """Bug 1+2 regression: an unrelated mutation must not corrupt other files'
    metadata. A file with an empty type must keep it after an unrelated
    add-user. The original port re-serialized EVERY object entry on every
    mutation and defaulted empty types to "DATA" on read, so adding a user
    corrupted unrelated files. Writes are now surgical and empty types are
    preserved."""
    fs = _make_fs()
    # File with an EMPTY type (path carries no :TYPE suffix).
    fs.write_file("SYSTEM/NOTYPE", b"x")
    assert fs.get_metadata("SYSTEM/NOTYPE").type == ""

    # Unrelated mutation: add a brand-new user.
    fs.add_user("BACKUP", 50)

    # Export + reload: the empty type must survive, not become "DATA".
    fs2 = NdfsFileSystem(fs.to_buffer())
    assert fs2.get_metadata("SYSTEM/NOTYPE").type == ""


def _with_unreserved(fs: NdfsFileSystem, value: int) -> NdfsFileSystem:
    """Write *value* into the stored Unreserved Pages word and open the image again. The value is one
    no formula gives, so a recount shows at once."""
    buf = bytearray(fs.to_buffer())
    write_uint32_be(buf, MASTER_BLOCK_OFFSET + 0x1C, value)
    return NdfsFileSystem(buf)


def _index_of(fs: NdfsFileSystem, name: str) -> int:
    for u in fs.get_users():
        if u.user_name == name:
            return u.user_index
    return -1


class TestStoredUnreservedCount:
    """The stored Unreserved Pages count (directory field 23B) is SINTRAN's own counter. Ronny decided
    2026-12-21 that the library keeps it and changes it only in the steps SINTRAN's code makes
    (NDInsight tools/sintran-segment-carver/versions/L-VSX-500/re/file-system-s3fs/routines/
    141531-DIRST/README.md); it is never worked out again from a formula."""

    def test_files_keep_the_stored_value(self):
        fs = _with_unreserved(_make_fs(40000), 4986)
        fs.write_file("SYSTEM/KEEP:DATA", b"x" * 3000)
        assert _raw_unreserved_pages(fs) == 4986
        fs.delete_file("SYSTEM/KEEP:DATA")
        assert _raw_unreserved_pages(fs) == 4986

    def test_lane2_dst4_steps(self):
        # Measured on lane 2 (SINTRAN III VSX/500 L, nd-lang tools/image/lane2-commands/DST4.cmds):
        # CREATE-USER 4986 -> 4986, GIVE-USER-SPACE 10 -> 4976, TAKE-USER-SPACE 5 -> 4981,
        # DELETE-USER -> 4986.
        fs = _with_unreserved(_make_fs(40000), 4986)
        assert fs.add_user("LANE2DST", 0)
        assert _raw_unreserved_pages(fs) == 4986
        idx = _index_of(fs, "LANE2DST")
        assert fs.update_user_quota(idx, 10)
        assert _raw_unreserved_pages(fs) == 4976
        assert fs.update_user_quota(idx, 5)
        assert _raw_unreserved_pages(fs) == 4981
        assert fs.remove_user(idx)
        assert _raw_unreserved_pages(fs) == 4986

    def test_give_refused_against_stored_value(self):
        fs = _with_unreserved(_make_fs(40000), 5)
        assert not fs.add_user("TOOBIG", 6)
        assert _index_of(fs, "TOOBIG") == -1
        assert _raw_unreserved_pages(fs) == 5
        assert fs.add_user("FITS", 5)
        assert _raw_unreserved_pages(fs) == 0
        assert not fs.update_user_quota(_index_of(fs, "FITS"), 6)
        assert _raw_unreserved_pages(fs) == 0

    def test_new_user_file_page_takes_one(self):
        # WUSER: users 0..31 share user-file data page 0; user 32 needs page 1 (T + 1 = 1).
        fs = _with_unreserved(_make_fs(40000), 4986)
        for i in range(1, 32):
            assert fs.add_user("WU%02d" % i, 0)
        assert _raw_unreserved_pages(fs) == 4986
        assert fs.add_user("WU32", 0)
        assert _index_of(fs, "WU32") == 32
        assert _raw_unreserved_pages(fs) == 4985

    def test_new_user_file_page_on_empty_pool_stops_by_name(self):
        # No user has an unused page left to take back (docs 7a), so the stop still fires.
        fs = _make_fs(40000)
        assert fs.update_user_quota(0, fs.get_user(0).pages_used)
        fs = _with_unreserved(fs, 0)
        for i in range(1, 32):
            assert fs.add_user("WZ%02d" % i, 0)
        with pytest.raises(NotImplementedError, match="not read"):
            fs.add_user("WZ32", 0)
        assert _index_of(fs, "WZ32") == -1
        assert _raw_unreserved_pages(fs) == 0

    def test_new_object_file_page_charged_to_user(self):
        fs = _with_unreserved(_make_fs(40000), 4986)
        assert fs.add_user("WOBUSER", 100)
        assert _raw_unreserved_pages(fs) == 4886
        idx = _index_of(fs, "WOBUSER")
        fs.write_file("WOBUSER/ONE:DATA", b"y" * NDFS_PAGE_SIZE)
        assert _raw_unreserved_pages(fs) == 4886
        # A second file of the same size goes in the same object-file page: the first took one page more.
        first = fs.get_user(idx).pages_used
        fs.write_file("WOBUSER/TWO:DATA", b"y" * NDFS_PAGE_SIZE)
        assert first - (fs.get_user(idx).pages_used - first) == 1
        assert _raw_unreserved_pages(fs) == 4886

    def test_object_file_turns_subindexed_takes_two(self):
        # WINDX: the new sub-index page and the new index page, 2, as on lane 2 (OBG7).
        fs = _with_unreserved(_make_fs(40000), 4986)
        for i in range(1, 65):
            assert fs.add_user("WX%02d" % i, 0)
        assert _raw_unreserved_pages(fs) == 4984  # users 32 and 64 each took a user-file page
        assert _index_of(fs, "WX64") == 64
        assert fs.update_user_quota(64, 10)
        assert _raw_unreserved_pages(fs) == 4974
        fs.write_file("WX64/SUB:DATA", b"z" * NDFS_PAGE_SIZE)
        assert _raw_unreserved_pages(fs) == 4972
        first = fs.get_user(64).pages_used
        fs.write_file("WX64/TWO:DATA", b"z" * NDFS_PAGE_SIZE)
        assert first - (fs.get_user(64).pages_used - first) == 1  # the object-file page went to WX64
        assert _raw_unreserved_pages(fs) == 4972

    def test_quota_raise_is_a_give(self):
        # A write past the reservation (not strict) raises it as a GIVE-USER-SPACE: the pages come off
        # the stored count, and it is refused (54B) when the count holds fewer.
        fs = _with_unreserved(_make_fs(40000), 4986)
        assert fs.add_user("RAISER", 0)
        idx = _index_of(fs, "RAISER")
        fs.write_file("RAISER/ONE:DATA", b"r" * NDFS_PAGE_SIZE)
        reserved = fs.get_user(idx).pages_reserved
        assert reserved > 0
        assert _raw_unreserved_pages(fs) == 4986 - reserved

        # Truly full: the count is 0 and SYSTEM has no unused reserved pages to give back.
        fs = _make_fs(40000)
        assert fs.update_user_quota(0, fs.get_user(0).pages_used)
        fs = _with_unreserved(fs, 0)
        assert fs.add_user("RAISER", 0)
        with pytest.raises(IOError):
            fs.write_file("RAISER/ONE:DATA", b"r" * NDFS_PAGE_SIZE)
        assert _raw_unreserved_pages(fs) == 0

    def test_fresh_floppy_copy_as_other_user_works(self):
        # Ronny's library convenience (2026-12-21), not SINTRAN: SYSTEM's unused reserved pages go
        # back into the count first, then the user's reservation is raised from it. SINTRAN itself
        # refuses such a write (75B, CUSED 055227B-055240B).
        fs = NdfsFileSystem.create_image(ImageCreationOptions(
            template=ImageTemplate.Floppy360KB, directory_name="FLOPCOPY"))
        assert _raw_unreserved_pages(fs) == 0
        sys_before = fs.get_user(0).pages_reserved
        assert fs.add_user("COPIER", 0)
        idx = _index_of(fs, "COPIER")
        fs.write_file("COPIER/FILE:DATA", b"f" * (3 * NDFS_PAGE_SIZE))
        res = fs.get_user(idx).pages_reserved
        assert res > 0
        assert fs.get_user(0).pages_reserved == sys_before - res
        assert _raw_unreserved_pages(fs) == 0
        again = NdfsFileSystem(fs.to_buffer(), read_only=True)
        assert again.get_user(0).pages_reserved == sys_before - res

    def test_short_write_takes_from_largest_unused_user(self):
        # Ronny's library convenience (2026-12-21), not SINTRAN: when the count and SYSTEM's unused
        # pages are not enough, unused reserved pages come back from the other users, the one with
        # the most unused first. Refused only when no page on the disc is free.
        fs = _make_fs(40000)
        assert fs.update_user_quota(0, fs.get_user(0).pages_used)
        assert fs.add_user("BIG", 100)
        assert fs.add_user("SMALL", 10)
        assert fs.add_user("WRITER", 0)
        fs = _with_unreserved(fs, 0)
        big, small, w = _index_of(fs, "BIG"), _index_of(fs, "SMALL"), _index_of(fs, "WRITER")
        big_before = fs.get_user(big).pages_reserved
        fs.write_file("WRITER/FILE:DATA", b"w" * (3 * NDFS_PAGE_SIZE))
        w_res = fs.get_user(w).pages_reserved
        assert w_res > 0
        assert fs.get_user(big).pages_reserved == big_before - w_res
        assert fs.get_user(small).pages_reserved == 10
        assert _raw_unreserved_pages(fs) == 0

    def test_new_user_file_page_takes_back_from_system(self):
        # Ronny's library convenience (2026-12-21), not SINTRAN (docs 7a): a new user-file page on an empty pool takes one unused page back from SYSTEM.
        fs = _with_unreserved(_make_fs(40000), 0)
        for i in range(1, 32):
            assert fs.add_user("WT%02d" % i, 0)
        sys_before = fs.get_user(0).pages_reserved
        assert fs.add_user("WT32", 0)
        assert _index_of(fs, "WT32") == 32
        assert fs.get_user(0).pages_reserved == sys_before - 1
        assert _raw_unreserved_pages(fs) == 0

    def test_object_file_turns_subindexed_takes_back_from_system(self):
        # Ronny's library convenience (2026-12-21), not SINTRAN (docs 7a): the object file turning sub-indexed on an empty pool takes its 2 pages
        # back from SYSTEM. The same take-back covers a new inner index page (the same check, need = 1).
        fs = _make_fs(40000)
        for i in range(1, 65):
            assert fs.add_user("WY%02d" % i, 0)
        assert _index_of(fs, "WY64") == 64
        assert fs.update_user_quota(64, 10)
        fs = _with_unreserved(fs, 0)
        sys_before = fs.get_user(0).pages_reserved
        fs.write_file("WY64/SUB:DATA", b"z" * NDFS_PAGE_SIZE)
        assert fs.get_user(0).pages_reserved == sys_before - 2
        assert _raw_unreserved_pages(fs) == 0

    def test_short_write_tie_takes_from_lower_user_number(self):
        # Ronny's library convenience (2026-12-21), not SINTRAN (docs 7a): on a tie in unused pages the lower user number gives first.
        fs = _make_fs(40000)
        assert fs.update_user_quota(0, fs.get_user(0).pages_used)
        assert fs.add_user("TIEA", 50)
        assert fs.add_user("TIEB", 50)
        assert fs.add_user("TIEW", 0)
        fs = _with_unreserved(fs, 0)
        a, bb, w = _index_of(fs, "TIEA"), _index_of(fs, "TIEB"), _index_of(fs, "TIEW")
        assert a < bb
        fs.write_file("TIEW/FILE:DATA", b"t" * (3 * NDFS_PAGE_SIZE))
        w_res = fs.get_user(w).pages_reserved
        assert w_res > 0
        assert fs.get_user(a).pages_reserved == 50 - w_res
        assert fs.get_user(bb).pages_reserved == 50

    def test_refused_add_user_changes_nothing(self):
        # A refused add-user (54B: the quota is more than the pool) is checked before any page is
        # taken back, so the disc is byte-identical afterwards.
        fs = _with_unreserved(_make_fs(40000), 0)
        for i in range(1, 32):
            assert fs.add_user("WR%02d" % i, 0)
        before = bytes(fs.to_buffer())
        assert not fs.add_user("WR32", 1)
        assert bytes(fs.to_buffer()) == before
