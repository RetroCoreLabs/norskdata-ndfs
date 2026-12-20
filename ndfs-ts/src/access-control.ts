/**
 * NDFS access control: determines permission level and checks operations.
 *
 * 3-tier hierarchy:
 *   Own    - user owns the file
 *   Friend - user is in owner's friend list
 *   Public - everyone else
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 1985-2026 Ronny Hansen
 * RetroCore Labs - https://github.com/RetroCoreLabs
 */

import { FileAccessType, FileOperationType } from './types.js';
import { ObjectEntry } from './object-entry.js';
import { UserEntry } from './user-entry.js';
import { UserFriend } from './user-friend.js';
import { AccessPermissions, PERM_READ, PERM_WRITE, PERM_APPEND, PERM_EXECUTE, PERM_DELETE } from './access-permissions.js';

/**
 * The 5 rights bits one user has to a file, as SINTRAN's GFIAC (S3FS 057771B) works them out.
 *
 * Owner: the owner group only. Friend (an in-use slot of the owner's 8 naming userIndex): the file's friend group AND
 * the slot's rights (bits 12-8). Anyone else, SYSTEM included: public. Nothing falls back to public (lane 2 S3OW1,
 * S3AC2, S3AC3, S3SY2).
 *
 * @param file The file's object entry.
 * @param userIndex The user's index in the file's directory.
 * @param owner The owner's user entry, or null when it is not found.
 * @param isOwner Whether the user is the owner; undefined means "userIndex equals the file's owner index" (same
 *   directory). NdfsFileSystem.getFileAccess passes it for a user in another directory.
 * @param mayBeFriend False when the user is not found in the file's directory: public only.
 * @returns The rights, 5 bits.
 */
export function fileRights(
  file: ObjectEntry,
  userIndex: number,
  owner: UserEntry | null,
  isOwner?: boolean,
  mayBeFriend = true,
): number {
  const own = isOwner ?? userIndex === file.userIndex;
  if (own) return file.accessBits & 0x1f;
  if (mayBeFriend && owner) {
    const slot = owner.getFriend(userIndex);
    if (slot) return ((file.accessBits >> 5) & 0x1f) & ((slot.bits >> 8) & 0x1f);
  }
  return (file.accessBits >> 10) & 0x1f;
}

/**
 * Determine the access level for a user relative to a file.
 */
export function getAccessLevel(
  file: ObjectEntry,
  user: UserEntry,
  owner: UserEntry,
): FileAccessType {
  if (user.userIndex === owner.userIndex) return FileAccessType.Own;
  if (owner.isFriend(user.userIndex)) return FileAccessType.Friend;
  return FileAccessType.Public;
}

/**
 * Get friend-specific permissions (if user is in owner's friend list).
 */
export function getFriendPermissions(
  user: UserEntry,
  owner: UserEntry,
): UserFriend | null {
  return owner.getFriend(user.userIndex);
}

/**
 * Map a FileOperationType to the corresponding permission bit.
 */
function operationToPermBit(operation: FileOperationType): number {
  switch (operation) {
    case FileOperationType.Read:
      return PERM_READ;
    case FileOperationType.Write:
      return PERM_WRITE;
    case FileOperationType.Append:
      return PERM_APPEND;
    case FileOperationType.Execute:
      return PERM_EXECUTE;
    case FileOperationType.Delete:
      return PERM_DELETE;
    case FileOperationType.List:
      return PERM_READ; // List uses read permission
  }
}

/**
 * Check if a user can perform an operation on a file (the rights from fileRights()).
 *
 * CORRECTED 2026-12-20: this said friend-specific permissions override the file's friend group. SINTRAN ANDs them
 * (lane 2 S3AC2; GFIAC, S3FS 057771B).
 */
export function checkAccess(
  file: ObjectEntry,
  user: UserEntry,
  owner: UserEntry,
  operation: FileOperationType,
): boolean {
  const accessLevel = getAccessLevel(file, user, owner);

  // Owner always checks own permissions
  if (accessLevel === FileAccessType.Own) {
    const perms = new AccessPermissions(file.accessBits);
    return perms.hasPermission(FileAccessType.Own, operationToPermBit(operation));
  }

  // Friend: the file's friend group AND the friend slot's own rights, with no fall back to public. Measured, lane 2
  // S3AC2: file RW,RW,RWACD and friend setting R gave read but NOT WRITE ACCESS (GFIAC, S3FS 057771B). Until 2026-12-20
  // the slot replaced the file's friend group here.
  if (accessLevel === FileAccessType.Friend) {
    return ((fileRights(file, user.userIndex, owner) >> operationToPermBit(operation)) & 1) === 1;
  }

  // Public
  const perms = new AccessPermissions(file.accessBits);
  return perms.hasPermission(FileAccessType.Public, operationToPermBit(operation));
}
