"""What one user may do with a file (NdfsFileSystem.get_file_access), as SINTRAN's GFIAC (S3FS 057771B) works it out.

Same cases as ndfs-c tests/test_file_access.c. Every expected answer comes from a lane-2 run or a read of the carve:
nd-lang docs/measurements/s3fs-vs-ndfs-c-2026-12-19.md row 76 and the sections after it; NDInsight
tools/sintran-segment-carver/versions/L-VSX-500/re/file-system-s3fs/routines/057771-GFIAC/README.md.
"""

from __future__ import annotations

import pytest

from ndfs.errors import OtherDirectoryError
from ndfs.filesystem import NdfsFileSystem
from ndfs.types import ImageCreationOptions, ImageTemplate

DIR_IX = 3  # the directory index the tests give this pack; the rules only compare it
FILE = "S3A/S3-F:DATA"
_BITS = {"R": 1, "W": 2, "A": 4, "C": 8, "D": 16}


def r(letters: str) -> int:
    """Rights letters as SINTRAN's access commands write them."""
    out = 0
    for ch in letters:
        out |= _BITS.get(ch, 0)
    return out


def word(pub: str, fri: str, own: str) -> int:
    """The access word "public,friend,own", as SET-FILE-ACCESS takes it."""
    return (r(pub) << 10) | (r(fri) << 5) | r(own)


def index_of(fs: NdfsFileSystem, name: str) -> int:
    for u in fs.get_users():
        if u.user_name == name:
            return u.user_index
    raise KeyError(name)


def pack(access: int) -> NdfsFileSystem:
    """Lane 2 S3AC1: owner S3A, users S3B (friend, own setting R) and S3C; S3-F:DATA in S3A."""
    fs = NdfsFileSystem.create_image(ImageCreationOptions(template=ImageTemplate.Smd75MB, directory_name="ACCESS"))
    for name in ("S3A", "S3B", "S3C"):
        fs.add_user(name, 100)
    fs.add_friend("S3A", "S3B", "R")
    fs.write_file(FILE, b"\x01")
    fs.set_file_access(FILE, access)
    return fs


def here(fs: NdfsFileSystem, user: str, field13b: int = 0) -> int:
    return fs.get_file_access(FILE, (DIR_IX << 8) | index_of(fs, user), None, DIR_IX, field13b)


def elsewhere(fs: NdfsFileSystem, name: str, index_at_home: int) -> int:
    return fs.get_file_access(FILE, ((DIR_IX + 1) << 8) | index_at_home, name, DIR_IX, 0)


def test_friend_gets_friend_group_and_own_setting():
    # S3AC2: RW,RW,RWACD and friend setting R: S3B read but got NOT WRITE ACCESS (RW AND R; no fall back to public).
    assert here(pack(word("RW", "RW", "RWACD")), "S3B") == r("R")


def test_other_user_gets_public():
    # S3AC3: S3C, not a friend, read and wrote with public RW.
    assert here(pack(word("RW", "RW", "RWACD")), "S3C") == r("RW")


def test_owner_gets_owner_group_only():
    # S3OW1: RWA,RWA,R: the owner read but got NOT WRITE ACCESS.
    assert here(pack(word("RWA", "RWA", "R")), "S3A") == r("R")


def test_system_has_no_bypass():
    # S3SY2: N,N,RWACD: SYSTEM got NOT READ ACCESS and NOT WRITE ACCESS.
    assert here(pack(word("N", "N", "RWACD")), "SYSTEM") == 0


def test_field_13b_bit_3_cuts_to_read_and_common():
    # GFIAC 060014B BSKP ONE 30. The measured fields (002001B main disc, 020401B floppy, write-protected or not) have
    # bit 3 clear: no cut.
    fs = pack(word("RWACD", "RWACD", "RWACD"))
    assert here(fs, "S3A", 0o002001) == r("RWACD")
    assert here(fs, "S3C", 0o020401) == r("RWACD")
    assert here(fs, "S3A", 0o002001 | 0o10) == r("RC")
    assert here(fs, "S3B", 0o10) == r("R")  # friend setting R, then the cut


def test_another_directory_without_a_name_stops():
    # The owner test compares the whole CUSER word (060021B-060027B); the lookup by name needs the name.
    fs = pack(word("RWACD", "RWACD", "RWACD"))
    with pytest.raises(OtherDirectoryError):
        fs.get_file_access(FILE, ((DIR_IX + 1) << 8) | index_of(fs, "S3A"), None, DIR_IX, 0)


def test_another_directory_friend_is_found_by_name():
    # GUSEN/GUSEI: S3B's index at home (77) says nothing; his index here names him in S3A's friend slot.
    assert elsewhere(pack(word("RW", "RW", "RWACD")), "S3B", 77) == r("R")


def test_another_directory_owner_name_is_not_the_owner():
    fs = pack(word("RW", "RW", "RWACD"))
    assert elsewhere(fs, "S3A", index_of(fs, "S3A")) == r("RW")


def test_another_directory_needs_the_exact_name():
    # No match, or a match only as an abbreviation (COMPS), gives public (060043B-060047B).
    fs = pack(word("RW", "RWACD", "RWACD"))
    assert elsewhere(fs, "NOBODY", 5) == r("RW")
    assert elsewhere(fs, "S3", 5) == r("RW")
    assert elsewhere(fs, "S3BX", 5) == r("RW")


def test_another_directory_index_0_gets_public():
    # SYSTEM is index 0 here: a friend from this directory, public from another (060043B-060047B).
    fs = pack(word("N", "RWACD", "RWACD"))
    assert index_of(fs, "SYSTEM") == 0
    fs.add_friend("S3A", "SYSTEM", "RWACD")
    assert here(fs, "SYSTEM") == r("RWACD")
    assert elsewhere(fs, "SYSTEM", 0) == 0


def test_missing_file():
    fs = pack(word("R", "R", "R"))
    with pytest.raises(FileNotFoundError):
        fs.get_file_access("S3A/NONE:DATA", (DIR_IX << 8) | index_of(fs, "S3A"), None, DIR_IX, 0)
