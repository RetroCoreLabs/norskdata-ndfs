"""
NDFS access control: determines permission level and checks operations.

3-tier hierarchy:
  Own    - user owns the file
  Friend - user is in owner's friend list
  Public - everyone else

SPDX-License-Identifier: MIT
Copyright (c) 1985-2026 Ronny Hansen
RetroCore Labs - https://github.com/RetroCoreLabs
"""
from __future__ import annotations

from typing import Optional

from ndfs.types import FileAccessType, FileOperationType
from ndfs.object_entry import ObjectEntry
from ndfs.user_entry import UserEntry
from ndfs.user_friend import UserFriend
from ndfs.access_permissions import (
    AccessPermissions,
    PERM_READ,
    PERM_WRITE,
    PERM_APPEND,
    PERM_EXECUTE,
    PERM_DELETE,
)


def file_rights(file: ObjectEntry, user_index: int, owner: Optional[UserEntry], is_owner: Optional[bool] = None,
                may_be_friend: bool = True) -> int:
    """The 5 rights bits one user has to a file, as SINTRAN's GFIAC (S3FS 057771B) works them out.

    Owner: the owner group only. Friend (an in-use slot of the owner's 8 naming user_index): the file's friend group
    AND the slot's rights (bits 12-8). Anyone else, SYSTEM included: public. Nothing falls back to public (lane 2
    S3OW1, S3AC2, S3AC3, S3SY2).

    Args:
        file: The file's object entry.
        user_index: The user's index in the file's directory.
        owner: The owner's user entry, or None when it is not found.
        is_owner: Whether the user is the owner; None means "user_index equals the file's owner index" (same
            directory). NdfsFileSystem.get_file_access passes it for a user in another directory.
        may_be_friend: False when the user is not found in the file's directory: public only.
    """
    if is_owner is None:
        is_owner = user_index == file.user_index
    if is_owner:
        return file.access_bits & 0x1F
    if may_be_friend and owner is not None:
        slot = owner.get_friend(user_index)
        if slot is not None:
            return ((file.access_bits >> 5) & 0x1F) & ((slot.bits >> 8) & 0x1F)
    return (file.access_bits >> 10) & 0x1F


def get_access_level(
    file: ObjectEntry,
    user: UserEntry,
    owner: UserEntry,
) -> FileAccessType:
    """Determine the access level for a user relative to a file."""
    if user.user_index == owner.user_index:
        return FileAccessType.Own
    if owner.is_friend(user.user_index):
        return FileAccessType.Friend
    return FileAccessType.Public


def get_friend_permissions(
    user: UserEntry,
    owner: UserEntry,
) -> Optional[UserFriend]:
    """Get friend-specific permissions (if user is in owner's friend list)."""
    return owner.get_friend(user.user_index)


def _operation_to_perm_bit(operation: FileOperationType) -> int:
    """Map a FileOperationType to the corresponding permission bit."""
    if operation == FileOperationType.Read:
        return PERM_READ
    elif operation == FileOperationType.Write:
        return PERM_WRITE
    elif operation == FileOperationType.Append:
        return PERM_APPEND
    elif operation == FileOperationType.Execute:
        return PERM_EXECUTE
    elif operation == FileOperationType.Delete:
        return PERM_DELETE
    elif operation == FileOperationType.List:
        return PERM_READ  # List uses read permission
    return PERM_READ


def check_access(
    file: ObjectEntry,
    user: UserEntry,
    owner: UserEntry,
    operation: FileOperationType,
) -> bool:
    """Check if a user can perform an operation on a file (the rights from file_rights()).

    CORRECTED 2026-12-20: this said friend-specific permissions override the file's friend group. SINTRAN ANDs
    them (lane 2 S3AC2; GFIAC, S3FS 057771B).
    """
    access_level = get_access_level(file, user, owner)

    # Owner always checks own permissions
    if access_level == FileAccessType.Own:
        perms = AccessPermissions(file.access_bits)
        return perms.has_permission(FileAccessType.Own, _operation_to_perm_bit(operation))

    # Friend: the file's friend group AND the friend slot's own rights, with no fall back to public. Measured, lane 2
    # S3AC2: file RW,RW,RWACD and friend setting R gave read but NOT WRITE ACCESS (GFIAC, S3FS 057771B). Until
    # 2026-12-20 the slot replaced the file's friend group here.
    if access_level == FileAccessType.Friend:
        return (file_rights(file, user.user_index, owner) >> _operation_to_perm_bit(operation)) & 1 == 1

    # Public
    perms = AccessPermissions(file.access_bits)
    return perms.has_permission(FileAccessType.Public, _operation_to_perm_bit(operation))
