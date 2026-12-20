"""File numbering on a 201-user SINTRAN K pack whose user 8 has a second object block.

`testdata/BIGDISK0-K-201users.img.gz` is a real SINTRAN III K pack captured on
2026-08-02 from a live machine, carrying **201 users** - the first pack anyone here
has had with more than 64 users AND a multi-block user at the same time.

On it, user 8 holds 300 files: block 0 in index-block group 0, and its block 1 in
group **4**, pages 2112-2119 - exactly where SINTRAN puts block 1 of user 8: block b of
user u is object-file pages b*2048 + u*8, index group 4b + u//64 (measured nd-lang lane 2
OBGK1/OBG13; carve ROBJE 055607B-055611B, FINDX, COBJE 061502B, which use this fixed
formula and move no block). Its files are FILE 0..299.

CORRECTED 2026-12-20. This file used to explain group 4 as a relocation (group 2, then
3, then 4, as users 136 and 200 were created) and to say the number is the RANK of the
group among the user's groups. Lane 2 S3FN1-S3FN2 (nd-lang 0eaab2174) disproved the rank:
with block 1 emptied by deletes, F512 in block 2 stays FILE 512, where the rank gives 256.
The number is block*256 + entry with the block from the position (``page // 2048``).
Which program wrote the group-2 and group-3 states is NOT VALIDATED. The assertions below
are unchanged and hold under the measured rule: they pin the numbering on a pack SINTRAN
itself wrote.
"""
from __future__ import annotations

import gzip
import os

import pytest

from ndfs.filesystem import NdfsFileSystem

FIXTURE = os.path.join(
    os.path.dirname(__file__), "..", "..", "testdata", "BIGDISK0-K-201users.img.gz"
)


@pytest.fixture(scope="module")
def pack():
    path = os.path.abspath(FIXTURE)
    if not os.path.exists(path):
        pytest.skip(f"captured pack not present: {path}")
    with gzip.open(path, "rb") as fh:
        return NdfsFileSystem(bytearray(fh.read()), read_only=True)


def numbers_of(pack, user_index):
    return sorted(
        e.file_number for e in pack.get_object_entries() if e.user_index == user_index
    )


def groups_of(pack, user_index):
    from ndfs.constants import ENTRIES_PER_PAGE, PAGES_PER_INDEX_BLOCK

    return sorted({
        (e.object_index // ENTRIES_PER_PAGE) // PAGES_PER_INDEX_BLOCK
        for e in pack.get_object_entries()
        if e.user_index == user_index
    })


def test_pack_has_more_than_sixty_four_users(pack):
    """If this fails the fixture was replaced and the rest of the file tests nothing."""
    assert len(pack.get_users()) == 201


def test_user_eights_block_one_is_in_group_four(pack):
    """Block 1 of user 8 is index group 4*1 + 8//64 = 4 (pages 2112-2119), SINTRAN's fixed place."""
    assert groups_of(pack, 8) == [0, 4]


def test_user_eight_is_numbered_zero_to_299(pack):
    """The old ``page // 512`` formula gave 0..255 then 1024..1067; ``page // 2048`` gives 0..299."""
    assert numbers_of(pack, 8) == list(range(300))


@pytest.mark.parametrize("user_index,expected", [(72, 6), (136, 3), (200, 2)])
def test_displacing_users_are_intact(pack, user_index, expected):
    """Relocating user 8's block disturbed none of the users that displaced it."""
    assert numbers_of(pack, user_index) == list(range(expected))


def test_high_users_own_their_files(pack):
    """A user past 63 still attributes correctly - byte 34 carries the true owner."""
    by_index = {u.user_index: u.user_name for u in pack.get_users()}
    assert by_index[200] == "BIGU200"
    assert len(numbers_of(pack, 200)) == 2
