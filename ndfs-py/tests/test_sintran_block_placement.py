"""Object blocks where SINTRAN puts them, file numbers from the position, and files the old placement wrote.

Measured on lane 2 of nd-lang and read in the SINTRAN L carve (see docs/NDFS-OBJECT-BLOCKS-SPEC.md 6.1):

- block b of user u is object-file pages b*2048 + u*8 .. +7 (OBG7, OBG13 on L; OBGK1 on K, nd-lang 8b9885d22;
  ROBJE 055607B-055611B, FINDX, COBJE 061502B use this fixed formula and move no block);
- a block-1 file the old rule put in group 1 (page 512..) is not seen by SINTRAN K (OBGK2, nd-lang bd9474b78);
- the file number is block*256 + entry with the block from the position: F512 stays FILE 512 after every
  block-1 file is deleted (S3FN1-S3FN2, nd-lang 0eaab2174);
- create writes word 16B := block << 12 (OBG7: F162, the first file of block 1, = 010000B);
- a new object page is charged to the file's user (row 27, WOBJE 056033B) and given back when a delete
  leaves it empty (row 29); an index page under the sub-index is an INDEXED pointer (row 31, WINDX).
  Rows are in nd-lang docs/measurements/s3fs-vs-ndfs-c-2026-12-19.md.

Same cases as ndfs-c tests/test_object_blocks.c.
"""
from __future__ import annotations

from ndfs.block_pointer import BlockPointer
from ndfs.constants import ENTRIES_PER_PAGE, FILES_PER_OBJECT_BLOCK
from ndfs.filesystem import NdfsFileSystem
from ndfs.object_entry import FT_INDEXED, compute_file_number, compute_file_number_k_record
from ndfs.types import ImageCreationOptions, ImageTemplate, PointerType

OLD_WAY_DATA = b"PLACED THE OLD WAY\x00"


def _make_fs(pages=6000, name="PLACE"):
    opts = ImageCreationOptions(template=ImageTemplate.Custom, directory_name=name, custom_pages=pages)
    return NdfsFileSystem.create_image(opts)


def _put(fs, n, user="SYSTEM", prefix="F", data=b"A"):
    fs.write_file(f"{user}/{prefix}{n:04d}:DATA", data)


def _entry(fs, name, user="SYSTEM"):
    for e in fs.get_object_entries():
        if e.full_name == name and e.user_name == user:
            return e
    return None


def _page_of(fs, name, user="SYSTEM"):
    e = _entry(fs, name, user)
    return None if e is None else e.object_index // ENTRIES_PER_PAGE


def _reopen(fs, read_only=False):
    return NdfsFileSystem(bytearray(fs.to_buffer()), read_only=read_only)


def _system(fs):
    return fs.get_users()[0]


def _block_one_pack():
    fs = _make_fs()
    fs.give_object_blocks("SYSTEM", 3)
    for i in range(FILES_PER_OBJECT_BLOCK + 1):
        _put(fs, i)
    return fs


# ---- file numbers ----

def test_file_number_vector():
    assert compute_file_number(0, 0) == 0
    assert compute_file_number(7 * 32 + 30, 0) == 254
    assert compute_file_number(2048 * 32, 0) == 256
    assert compute_file_number(2112 * 32 + 19, 8) == 275
    assert compute_file_number(8 * 32, 1) == 0
    assert compute_file_number(2040 * 32, 255) == 0
    assert compute_file_number((15 * 2048 + 2040 + 7) * 32 + 31, 255) == 4095   # last file of the last block
    assert compute_file_number(64 * 8 * 32, 64) == 0
    assert compute_file_number(8 * 32, 2) < 0
    # F0500 at 18483, user 8: page 577, block 1 under the OLD rule only - SINTRAN K does not see it (OBGK2).
    assert compute_file_number(18483, 8) < 0
    assert compute_file_number_k_record(18483, 8) == 307


def test_number_above_an_empty_block_comes_from_the_position():
    """S3FN1-S3FN2: F512 stays FILE 512 after every block-1 file is deleted; the rank rule gave 256."""
    fs = _make_fs()
    fs.give_object_blocks("SYSTEM", 2)
    for i in range(2 * FILES_PER_OBJECT_BLOCK + 1):
        _put(fs, i)
    for i in range(FILES_PER_OBJECT_BLOCK, 2 * FILES_PER_OBJECT_BLOCK):
        fs.delete_file(f"SYSTEM/F{i:04d}:DATA")
    assert _entry(fs, "F0512:DATA").file_number == 512
    fs2 = _reopen(fs, read_only=True)
    assert _entry(fs2, "F0512:DATA").file_number == 512
    assert _entry(fs2, "F0255:DATA").file_number == 255


# ---- placement ----

def test_block_one_is_at_page_2048():
    fs = _block_one_pack()
    assert _page_of(fs, "F0000:DATA") == 0
    assert _page_of(fs, "F0256:DATA") == 2048


def test_user_eight_block_one_is_at_page_2112():
    fs = _make_fs(pages=20000)
    for i in range(1, 9):
        fs.add_user(f"USR{i}", 2000 if i == 8 else 0)  # only USR8 writes; the pool cannot give all 2000 (54B)
    assert fs.get_user(8).user_name == "USR8"
    fs.give_object_blocks("USR8", 1)
    for i in range(FILES_PER_OBJECT_BLOCK + 1):
        _put(fs, i, user="USR8", prefix="G")
    assert _page_of(fs, "G0000:DATA", "USR8") == 64
    assert _page_of(fs, "G0256:DATA", "USR8") == 2112


def test_highest_user_block_one_is_at_page_4088():
    fs = _make_fs(pages=30000)
    for i in range(1, 256):
        fs.add_user(f"U{i}", 600 if i == 255 else 0)  # only U255 writes; the pool cannot give all 600 (54B)
    assert fs.get_user(255).user_name == "U255"
    fs.give_object_blocks("U255", 1)
    for i in range(FILES_PER_OBJECT_BLOCK + 1):
        _put(fs, i, user="U255", prefix="H")
    assert _page_of(fs, "H0000:DATA", "U255") == 2040
    assert _page_of(fs, "H0256:DATA", "U255") == 4088


def test_block_fifteen_is_at_page_30720():
    fs = _make_fs(pages=20000)
    fs.give_object_blocks("SYSTEM", 15)
    for i in range(15 * FILES_PER_OBJECT_BLOCK + 1):
        _put(fs, i)
    e = _entry(fs, "F3840:DATA")
    assert e.object_index // ENTRIES_PER_PAGE == 30720
    assert e.file_number == 3840
    assert e.file_type_flags >> 12 == 15 and e.file_type == 0
    assert not e.sintran_cannot_see


def test_k_record_placement_is_still_there_as_an_option():
    fs = _make_fs()
    fs.set_object_block_placement("k_record")
    fs.give_object_blocks("SYSTEM", 1)
    for i in range(FILES_PER_OBJECT_BLOCK + 1):
        _put(fs, i)
    assert _page_of(fs, "F0256:DATA") == 512


def test_block_one_entry_carries_its_block_in_word_16():
    fs = _block_one_pack()
    e255, e256 = _entry(fs, "F0255:DATA"), _entry(fs, "F0256:DATA")
    # Word 16B is octal: word 14 = bytes 28-29 (file_type_flags). Read raw 2026-12-20: on the OBGK1 disc SINTRAN K
    # made KF003 (file 254) with word 16B = 0 and KF004 (file 256, first of block 1) with 010000B; on BIGDISK0-K-100
    # BIGMAN F0250 = 000020B and F0500 (FILE 307) = 010020B. Bytes 32-33 are 0 in all four. Lane 2 OBG7 (L) gives the
    # same 010000B for F162.
    assert e255.file_type_flags >> 12 == 0 and (e255.disk_object_index & 0xFF) == 0xFF
    assert e256.file_type_flags >> 12 == 1 and (e256.disk_object_index & 0xFF) == 0
    assert e256.file_type_flags & 0x0FFF == FT_INDEXED and e256.file_type == 0
    assert e256.file_type_as_text == "DATA"
    fs.write_file("SYSTEM/F0256:DATA", b"AGAIN")  # writing it again keeps the block
    assert _entry(fs, "F0256:DATA").file_type_flags == (1 << 12) | FT_INDEXED


# ---- object pages: charged, given back, linked as indexed, counted ----

def test_block_one_object_page_is_charged_and_given_back():
    fs = _make_fs()
    fs.give_object_blocks("SYSTEM", 3)
    for i in range(FILES_PER_OBJECT_BLOCK):
        _put(fs, i)
    u_a = _system(fs).pages_used
    _put(fs, FILES_PER_OBJECT_BLOCK)                       # F0256, block 1
    f_b, u_b = fs.get_free_pages(), _system(fs).pages_used
    fs.delete_file("SYSTEM/F0010:DATA")                    # its object page keeps other entries
    f_c, u_c = fs.get_free_pages(), _system(fs).pages_used
    c = f_c - f_b
    assert c >= 1 and u_b - c == u_c
    assert u_a + c + 1 == u_b                              # row 27: the object page is charged
    fs.delete_file("SYSTEM/F0256:DATA")
    assert fs.get_free_pages() == f_c + c + 1              # row 29: the emptied object page comes back
    assert _system(fs).pages_used == u_c - (c + 1)


def test_subindex_links_index_pages_as_indexed():
    fs = _block_one_pack()
    mb = fs.get_master_block()
    assert mb.object_file_pointer.type == PointerType.SubIndexed
    sub = fs.read_disk_page(mb.object_file_pointer.block_id)
    linked = 0
    for k in range(512):
        q = BlockPointer.from_bytes(sub, k * 4)
        if q.is_valid():
            linked += 1
            assert q.type == PointerType.Indexed
            assert sub[k * 4] == 0x40
    assert linked >= 2


def test_quota_count_includes_block_one_object_page():
    fs = _block_one_pack()
    assert fs._count_user_object_pages(0) == 9           # 8 pages of block 0 and 1 of block 1


# ---- files the old placement wrote: shown, read, moved ----

def _old_way_fs():
    fs = _make_fs(name="OLDW")
    fs.set_object_block_placement("k_record")
    fs.give_object_blocks("SYSTEM", 1)
    for i in range(FILES_PER_OBJECT_BLOCK):
        _put(fs, i)
    fs.write_file("SYSTEM/F0256:DATA", OLD_WAY_DATA)
    assert _page_of(fs, "F0256:DATA") == 512
    return _reopen(fs)


def test_old_way_file_is_listed_read_and_marked():
    fs = _old_way_fs()
    e = _entry(fs, "F0256:DATA")
    assert e.sintran_cannot_see
    assert e.file_number == 256
    assert not _entry(fs, "F0000:DATA").sintran_cannot_see
    assert fs.read_file("SYSTEM/F0256:DATA") == OLD_WAY_DATA


def test_moving_an_old_way_file_puts_it_where_sintran_looks():
    fs = _old_way_fs()
    moved = fs.move_files_sintran_cannot_see()
    assert len(moved) == 1
    fs2 = _reopen(fs)
    e = _entry(fs2, "F0256:DATA")
    assert e.object_index == 2048 * 32
    assert not e.sintran_cannot_see
    assert compute_file_number(e.object_index, 0) == 256
    assert e.file_type_flags >> 12 == 1
    assert fs2.read_file("SYSTEM/F0256:DATA") == OLD_WAY_DATA
    assert fs2.move_files_sintran_cannot_see() == []
    assert _system(fs2).pages_used == _system(fs).pages_used


def test_old_and_new_on_one_disc_the_move_takes_the_next_free_entry():
    fs = _old_way_fs()
    fs.write_file("SYSTEM/NEWONE:DATA", b"B")
    new = _entry(fs, "NEWONE:DATA")
    assert new.object_index == 2048 * 32 and new.file_number == 256 and not new.sintran_cannot_see
    fs.move_files_sintran_cannot_see()
    e = _entry(fs, "F0256:DATA")
    assert e.object_index == 2048 * 32 + 1
    assert compute_file_number(e.object_index, 0) == 257
    assert fs.read_file("SYSTEM/F0256:DATA") == OLD_WAY_DATA
    assert _entry(fs, "NEWONE:DATA").object_index == 2048 * 32
