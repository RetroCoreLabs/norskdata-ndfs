"""TAKE-OBJECT-BLOCKS, deleting an open file and strict quota, as SINTRAN does them.

Rows of nd-lang docs/measurements/s3fs-vs-ndfs-c-2026-12-19.md; same cases as ndfs-c (983534e, 4132988, bff2600):

- TAKE-OBJECT-BLOCKS (TAOBL/GIOBL, S3FS 145064B-145153B; lane 2 OBG5, OBG6): below one block is error 174B (ILLEGAL
  PARAMETER); while the allocated count is above the new maximum the top allocated block must be empty, else 052B
  (USER HAS FILES) and nothing is written; empty blocks lower the allocated count.
- Row 57: DLOBJ (S3FS 064146B) refuses to delete a file whose current open count (bytes 36-37) is not 0, error 105B,
  and changes nothing (064175B-064201B).
- Row 45: SINTRAN refuses a write past the user's reserved pages, error 75B (CUSED, S3FS 055227B-055240B). The library
  raises the reservation by default (host tools rely on it, Ronny 2026-12-19); strict mode refuses like SINTRAN.
"""

from __future__ import annotations

import pytest

from ndfs.errors import FileOpenError, ObjectBlocksInUseError, QuotaError
from ndfs.filesystem import NdfsFileSystem
from ndfs.types import ImageCreationOptions, ImageTemplate

FILES = 256


def _make_fs(pages: int = 6000) -> NdfsFileSystem:
    return NdfsFileSystem.create_image(
        ImageCreationOptions(template=ImageTemplate.Custom, directory_name="RULES", custom_pages=pages)
    )


def _put(fs: NdfsFileSystem, n: int, user: str = "SYSTEM") -> None:
    fs.write_file(f"{user}/F{n:04d}:DATA", b"A")


def _entry(fs: NdfsFileSystem, name: str, user: str = "SYSTEM"):
    for e in fs.get_object_entries():
        if e.full_name == name and e.user_name == user:
            return e
    return None


def _system(fs: NdfsFileSystem):
    return fs.get_users()[0]


# ---- TAKE-OBJECT-BLOCKS ----


def test_take_below_one_block_is_refused():
    fs = _make_fs()
    fs.give_object_blocks("SYSTEM", 1)
    with pytest.raises(ValueError):
        fs.take_object_blocks("SYSTEM", 2)
    assert _system(fs).max_object_blocks == 2


def test_take_drops_empty_blocks_and_lowers_the_allocated_count():
    # OBG6: after DELETE-FILE of the only file of block 1, TAKE left the allocated count at block 0 only.
    fs = _make_fs()
    fs.give_object_blocks("SYSTEM", 3)
    for i in range(FILES + 1):
        _put(fs, i)
    assert _system(fs).allocated_object_blocks == 2
    fs.delete_file("SYSTEM/F0256:DATA")
    assert fs.take_object_blocks("SYSTEM", 3) == 1
    user = _system(fs)
    assert user.max_object_blocks == 1 and user.allocated_object_blocks == 1
    reopened = NdfsFileSystem(bytearray(fs.to_buffer()))
    assert reopened.get_users()[0].max_object_blocks == 1
    assert reopened.get_users()[0].allocated_object_blocks == 1


def test_take_refuses_a_block_that_holds_files():
    fs = _make_fs()
    fs.give_object_blocks("SYSTEM", 3)
    for i in range(FILES + 1):
        _put(fs, i)
    with pytest.raises(ObjectBlocksInUseError):
        fs.take_object_blocks("SYSTEM", 3)
    user = _system(fs)
    assert user.max_object_blocks == 4 and user.allocated_object_blocks == 2


def test_take_refuses_when_a_higher_block_holds_files_over_an_empty_one():
    # Files in blocks 0 and 2, block 1 emptied. Lowering to 2 blocks removes block 2 first, and it holds F0512:
    # SINTRAN refuses (top allocated block not empty). Counting the groups in use (2) would wrongly allow it.
    fs = _make_fs()
    fs.give_object_blocks("SYSTEM", 3)
    for i in range(2 * FILES + 1):
        _put(fs, i)
    for i in range(FILES, 2 * FILES):
        fs.delete_file(f"SYSTEM/F{i:04d}:DATA")
    with pytest.raises(ObjectBlocksInUseError):
        fs.take_object_blocks("SYSTEM", 2)
    assert _system(fs).max_object_blocks == 4
    assert _entry(fs, "F0512:DATA").file_number == 512


# ---- deleting an open file (row 57) ----


def test_delete_refuses_an_open_file():
    fs = _make_fs()
    fs.write_file("SYSTEM/OPEN1:DATA", b"STILL HERE")
    e = _entry(fs, "OPEN1:DATA")
    e.current_open_count = 1   # as SINTRAN leaves an open file on the disc; set up through the page writer
    fs._write_object_page(e.object_index)
    reopened = NdfsFileSystem(bytearray(fs.to_buffer()))
    assert _entry(reopened, "OPEN1:DATA").current_open_count == 1
    free_before = reopened.get_free_pages()
    with pytest.raises(FileOpenError):
        reopened.delete_file("SYSTEM/OPEN1:DATA")
    assert reopened.read_file("SYSTEM/OPEN1:DATA") == b"STILL HERE"
    assert reopened.get_free_pages() == free_before


# ---- strict quota (row 45) ----


def test_strict_quota_refuses_past_the_reservation():
    fs = _make_fs()
    assert fs.add_user("ALPHA", 10)
    fs.set_strict_quota(True)
    fs.write_file("ALPHA/SMALL:DATA", b"S" * 1024)
    alpha = fs.get_user(1)
    used, reserved, free = alpha.pages_used, alpha.pages_reserved, fs.get_free_pages()
    with pytest.raises(QuotaError):
        fs.write_file("ALPHA/BIG:DATA", b"B" * (11 * 2048))
    with pytest.raises(QuotaError):
        fs.write_file("ALPHA/SMALL:DATA", b"G" * (11 * 2048))      # growing the old file
    with pytest.raises(QuotaError):
        fs.create_contiguous_file("ALPHA/RUN:DATA", 11)
    alpha = fs.get_user(1)
    assert (alpha.pages_used, alpha.pages_reserved, fs.get_free_pages()) == (used, reserved, free)
    assert fs.read_file("ALPHA/SMALL:DATA") == b"S" * 1024
    assert _entry(fs, "BIG:DATA", "ALPHA") is None


def test_default_quota_still_grows_the_reservation():
    fs = _make_fs()
    assert fs.add_user("ALPHA", 10)
    fs.write_file("ALPHA/BIG:DATA", b"B" * (11 * 2048))
    assert fs.get_user(1).pages_reserved > 10
