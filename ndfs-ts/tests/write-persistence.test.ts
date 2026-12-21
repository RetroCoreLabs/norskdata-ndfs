import { describe, it, expect } from 'vitest';
import { NdfsFileSystem } from '../src/ndfs-filesystem.js';
import { ImageTemplate } from '../src/types.js';
import { NDFS_PAGE_SIZE, MASTER_BLOCK_OFFSET, EXTENDED_INFO_OFFSET } from '../src/constants.js';
import { readUint32BE, writeUint32BE } from '../src/endian.js';
import { applyAccessTriple } from '../src/access-permissions.js';

function createFS(pages: number = 4000): NdfsFileSystem {
  return NdfsFileSystem.createImage({
    template: ImageTemplate.Custom,
    customPages: pages,
    directoryName: 'PERSIST',
  });
}

/** Read the on-disk "Unreserved Pages" field directly from page 0, bypassing the filesystem API. */
function readOnDiskUnreservedPages(fsys: NdfsFileSystem): number {
  const page0 = fsys.toBuffer().subarray(0, NDFS_PAGE_SIZE);
  return readUint32BE(page0, MASTER_BLOCK_OFFSET + 0x1c);
}

/** Read the raw 16-byte Extended Info Block (page 0, offset 0x07D0), including its checksum. */
function readExtendedInfoBytes(fsys: NdfsFileSystem): Uint8Array {
  const page0 = fsys.toBuffer().subarray(0, NDFS_PAGE_SIZE);
  return page0.slice(EXTENDED_INFO_OFFSET, EXTENDED_INFO_OFFSET + 16);
}

describe('WritePersistence', () => {
  it('write file, export to buffer, re-open, verify data byte-for-byte', () => {
    const fs1 = createFS();
    const data = new Uint8Array(500);
    for (let i = 0; i < data.length; i++) data[i] = (i * 7 + 13) & 0xFF;
    fs1.writeFile('SYSTEM/PERSIST:DATA', data);

    const buf = fs1.toBuffer();
    const fs2 = new NdfsFileSystem(buf);
    const read = fs2.readFile('SYSTEM/PERSIST:DATA');
    expect(read.length).toBe(data.length);
    for (let i = 0; i < data.length; i++) {
      expect(read[i]).toBe(data[i]);
    }
  });

  it('write multiple files, re-mount, verify all present', () => {
    const fs1 = createFS();
    for (let i = 0; i < 5; i++) {
      fs1.writeFile(`SYSTEM/FILE${i}:DATA`, new TextEncoder().encode(`content-${i}`));
    }

    const fs2 = new NdfsFileSystem(fs1.toBuffer());
    const entries = fs2.listDirectory('SYSTEM');
    expect(entries.length).toBe(5);

    for (let i = 0; i < 5; i++) {
      const content = new TextDecoder().decode(fs2.readFile(`SYSTEM/FILE${i}:DATA`));
      expect(content).toBe(`content-${i}`);
    }
  });

  it('add user, write to buffer, re-mount, verify user exists', () => {
    const fs1 = createFS();
    fs1.addUser('TESTUSER', 100);

    const fs2 = new NdfsFileSystem(fs1.toBuffer());
    const users = fs2.getUsers();
    expect(users.length).toBe(2);
    const found = users.find((u) => u.userName === 'TESTUSER');
    expect(found).toBeDefined();
    expect(found!.pagesReserved).toBe(100);
  });

  it('delete file, re-mount, verify deleted', () => {
    const fs1 = createFS();
    fs1.writeFile('SYSTEM/TEMP:DATA', new TextEncoder().encode('temporary'));
    fs1.deleteFile('SYSTEM/TEMP:DATA');

    const fs2 = new NdfsFileSystem(fs1.toBuffer());
    expect(fs2.fileExists('SYSTEM/TEMP:DATA')).toBe(false);
    expect(fs2.listDirectory('SYSTEM').length).toBe(0);
  });

  it('modify user quota, re-mount, verify', () => {
    const fs1 = createFS();
    // The whole unreserved pool: SINTRAN refuses more (GIVE-USER-SPACE error 54B).
    const quota = fs1.getUser(0)!.pagesReserved + fs1.getMasterBlock().unreservedPages;
    expect(fs1.updateUserQuota(0, quota)).toBe(true);

    const fs2 = new NdfsFileSystem(fs1.toBuffer());
    expect(fs2.getUser(0)!.pagesReserved).toBe(quota);
  });

  it('new files get a self-referential version chain and [user|slot] index', () => {
    const fs = createFS();
    fs.writeFile('SYSTEM/A:TEXT', new Uint8Array([1, 2, 3]));
    fs.writeFile('SYSTEM/B:TEXT', new Uint8Array([4, 5, 6]));
    for (const e of fs.getObjectEntries()) {
      expect(e.nextVersion).toBe(e.diskObjectIndex);
      expect(e.prevVersion).toBe(e.diskObjectIndex);
      expect((e.diskObjectIndex >> 8) & 0xff).toBe(e.userIndex);
    }
  });

  it('new file lands in the owning user region (object index high byte = user)', () => {
    const fs = createFS();
    fs.addUser('GUEST', 200);
    const guest = fs.listDirectory('').find((e) => e.name === 'GUEST');
    expect(guest).toBeDefined();
    fs.writeFile('GUEST/HELLO:TEXT', new Uint8Array([1, 2]));
    const e = fs.getObjectEntry('HELLO', 'GUEST')!;
    expect(e.userIndex).not.toBe(0);
    expect((e.diskObjectIndex >> 8) & 0xff).toBe(e.userIndex);
    expect(e.objectIndex).toBeGreaterThanOrEqual(e.userIndex * 256);
    expect(e.objectIndex).toBeLessThan((e.userIndex + 1) * 256);
    expect(e.nextVersion).toBe(e.diskObjectIndex);
    // survives a round-trip
    const fs2 = new NdfsFileSystem(fs.toBuffer());
    const e2 = fs2.getObjectEntry('HELLO', 'GUEST')!;
    expect((e2.diskObjectIndex >> 8) & 0xff).toBe(e2.userIndex);
  });

  it('deleting the sole file on a page clears it (no reappear)', () => {
    const fs = createFS();
    fs.writeFile('SYSTEM/ONLY:DATA', new Uint8Array([1]));
    fs.deleteFile('SYSTEM/ONLY:DATA');
    const fs2 = new NdfsFileSystem(fs.toBuffer());
    expect(fs2.fileExists('SYSTEM/ONLY:DATA')).toBe(false);
    expect(fs2.getObjectEntries().length).toBe(0);
  });

  it('deleted file stays deleted after export + re-open', () => {
    const fs = createFS();
    fs.writeFile('SYSTEM/A:TEXT', new Uint8Array([1]));
    fs.writeFile('SYSTEM/B:TEXT', new Uint8Array([2]));
    fs.deleteFile('SYSTEM/A:TEXT');
    const fs2 = new NdfsFileSystem(fs.toBuffer());
    expect(fs2.fileExists('SYSTEM/A:TEXT')).toBe(false);
    expect(fs2.fileExists('SYSTEM/B:TEXT')).toBe(true);
  });

  it('friend add/list/remove + persistence + error cases', () => {
    const fs = createFS();
    fs.addUser('ALICE', 100);
    fs.addUser('BOB', 100);

    fs.addFriend('ALICE', 'BOB', 'RW');
    const fr = fs.listFriends('ALICE');
    expect(fr.length).toBe(1);
    expect(fr[0].name).toBe('BOB');
    expect(fr[0].perms).toBe('RW---');

    // Already a friend -> throws.
    expect(() => fs.addFriend('ALICE', 'BOB', 'R')).toThrow();
    // Unknown friend name -> throws.
    expect(() => fs.addFriend('ALICE', 'NOBODY', 'R')).toThrow();

    // Survives export + reload.
    const fs2 = new NdfsFileSystem(fs.toBuffer());
    const fr2 = fs2.listFriends('ALICE');
    expect(fr2.length).toBe(1);
    expect(fr2[0].name).toBe('BOB');

    // Remove.
    fs.removeFriend('ALICE', 'BOB');
    expect(fs.listFriends('ALICE').length).toBe(0);
    expect(() => fs.removeFriend('ALICE', 'BOB')).toThrow();
  });

  it('@SET-FRIEND-ACCESS changes an existing friend in place', () => {
    const fs = createFS();
    for (const u of ['ALICE', 'BOB', 'CAROL']) fs.addUser(u, 100);
    fs.addFriend('ALICE', 'BOB', 'RWA');
    fs.addFriend('ALICE', 'CAROL', 'R');

    // The manual's example: @SET-FRIEND-ACCESS BUDDY,W
    fs.setFriendAccess('ALICE', 'BOB', 'W');
    expect(fs.listFriends('ALICE').map((f) => [f.name, f.perms])).toEqual([
      ['BOB', '-W---'],
      ['CAROL', 'R----'],
    ]);

    // "N" keeps BOB on the list with no rights; "" is no change.
    fs.setFriendAccess('ALICE', 'BOB', 'N');
    fs.setFriendAccess('ALICE', 'CAROL', '');
    expect(fs.listFriends('ALICE').map((f) => [f.name, f.perms])).toEqual([
      ['BOB', '-----'],
      ['CAROL', 'R----'],
    ]);

    expect(() => fs.setFriendAccess('BOB', 'ALICE', 'R')).toThrow(); // not a friend
    expect(() => fs.setFriendAccess('NOBODY', 'BOB', 'R')).toThrow(); // no such owner
    expect(() => fs.setFriendAccess('ALICE', 'BOB', 'RX')).toThrow();
    expect(() => fs.setFriendAccess('ALICE', 'BOB', 'NR')).toThrow();

    fs.setFriendAccess('ALICE', 'BOB', 'rwacd');
    const fs2 = new NdfsFileSystem(fs.toBuffer());
    expect(fs2.listFriends('ALICE')[0].perms).toBe('RWACD');
  });

  it('@SET-FILE-ACCESS on an existing file, from SINTRAN form', () => {
    const fs = createFS();
    fs.addUser('ALICE', 100);
    fs.writeFile('ALICE/F-1:DATA', new Uint8Array([0x58]));
    const before = fs.getObjectEntry('F-1', 'ALICE', 'DATA')!.accessBits;
    fs.setFileAccess('ALICE/F-1:DATA', applyAccessTriple(before, 'N,N,RWACD'));
    expect(fs.getObjectEntry('F-1', 'ALICE', 'DATA')!.accessBits).toBe(0x001f);
    const fs2 = new NdfsFileSystem(fs.toBuffer());
    expect(fs2.getObjectEntry('F-1', 'ALICE', 'DATA')!.accessBits).toBe(0x001f);
    expect(() => fs.setFileAccess('ALICE/NONE:DATA', 0)).toThrow();
  });

  it('@SET-DEFAULT-FILE-ACCESS sets and persists the user default', () => {
    const fs = createFS();
    fs.addUser('ALICE', 100);
    const bits = applyAccessTriple(fs.getDefaultFileAccess('ALICE'), 'N,RWA,RWACD');
    fs.setDefaultFileAccess('ALICE', bits);
    expect(fs.getDefaultFileAccess('ALICE')).toBe(0x00ff);
    const fs2 = new NdfsFileSystem(fs.toBuffer());
    expect(fs2.getDefaultFileAccess('ALICE')).toBe(0x00ff);
    expect(() => fs.setDefaultFileAccess('NOBODY', 0)).toThrow();
    expect(() => fs.getDefaultFileAccess('NOBODY')).toThrow();
  });

  // Bug 1+2 regression: an unrelated mutation must not corrupt other files'
  // metadata. A file with an empty type must keep it after an unrelated
  // add-user. The original port re-serialized EVERY object entry on every
  // mutation and defaulted empty types to 'DATA' on read, so adding a user
  // corrupted unrelated files. Writes are now surgical and empty types are
  // preserved.
  it('surgical write preserves an empty type across an unrelated mutation', () => {
    const fs = createFS();
    // File with an EMPTY type (path carries no :TYPE suffix).
    fs.writeFile('SYSTEM/NOTYPE', new Uint8Array([0x78]));
    expect(fs.getMetadata('SYSTEM/NOTYPE')!.type).toBe('');

    // Unrelated mutation: add a brand-new user.
    fs.addUser('BACKUP', 50);

    // Export + reload: the empty type must survive, not become 'DATA'.
    const fs2 = new NdfsFileSystem(fs.toBuffer());
    expect(fs2.getMetadata('SYSTEM/NOTYPE')!.type).toBe('');
  });

  // The master block's "Unreserved Pages" field (page 0, offset 0x1C of the 32-byte master block) is the
  // pool for user quotas, not a free page count. SINTRAN keeps it as capacity - bit file pages - 4 minus
  // the sum of the users' reserved pages (measured, docs/NDFS-ALLOCATION-RULES.md section 7a). Files do
  // not change it; giving, changing and taking away quota does.
  it('master block unreserved pages: fresh image value', () => {
    const fs = createFS();
    // createFS makes a custom image; SYSTEM holds the default quota.
    const sys = fs.getUser(0)!;
    const total = fs.getFreePages() + fs.getUsedPages();
    expect(readOnDiskUnreservedPages(fs)).toBe(total - 1 - 4 - sys.pagesReserved);
  });

  it('master block unreserved pages: files do not change the pool', () => {
    const fs = createFS();
    const base = readOnDiskUnreservedPages(fs);
    fs.writeFile('SYSTEM/A:DATA', new Uint8Array(3000));
    expect(readOnDiskUnreservedPages(fs)).toBe(base);
    fs.deleteFile('SYSTEM/A:DATA');
    expect(readOnDiskUnreservedPages(fs)).toBe(base);
  });

  it('master block unreserved pages: quota changes move the pool', () => {
    const fs = createFS(2000);
    const base = readOnDiskUnreservedPages(fs);
    expect(fs.addUser('ALPHA', 100)).toBe(true);
    expect(readOnDiskUnreservedPages(fs)).toBe(base - 100);
    const index = fs.getUsers().find((u) => u.userName === 'ALPHA')!.userIndex;
    expect(fs.updateUserQuota(index, 300)).toBe(true);
    expect(readOnDiskUnreservedPages(fs)).toBe(base - 300);
    expect(fs.updateUserQuota(index, 50)).toBe(true);
    expect(readOnDiskUnreservedPages(fs)).toBe(base - 50);
    expect(fs.removeUser(index)).toBe(true);
    expect(readOnDiskUnreservedPages(fs)).toBe(base);
  });

  it('does not touch the Extended Info Block checksum when persisting unreserved pages', () => {
    const fs = createFS();
    const extBefore = readExtendedInfoBytes(fs);

    fs.writeFile('SYSTEM/A:DATA', new Uint8Array(1000));
    fs.writeFile('SYSTEM/B:DATA', new Uint8Array(2000));
    fs.deleteFile('SYSTEM/A:DATA');
    fs.addUser('BACKUP', 50);

    const extAfter = readExtendedInfoBytes(fs);
    expect(Array.from(extAfter)).toEqual(Array.from(extBefore));
  });
});

/** Write `value` into the stored Unreserved Pages word and open the image again. The value is one no
 * formula gives, so a recount shows at once. */
function withUnreserved(fsys: NdfsFileSystem, value: number): NdfsFileSystem {
  const buf = new Uint8Array(fsys.toBuffer());
  writeUint32BE(buf, MASTER_BLOCK_OFFSET + 0x1c, value);
  return new NdfsFileSystem(buf);
}

function indexOf(fsys: NdfsFileSystem, name: string): number {
  for (const u of fsys.getUsers()) if (u.userName === name) return u.userIndex;
  return -1;
}

const pad2 = (i: number): string => (i < 10 ? '0' : '') + i;

// The stored Unreserved Pages count (directory field 23B) is SINTRAN's own counter. Ronny decided
// 2026-12-21 that the library keeps it and changes it only in the steps SINTRAN's code makes (NDInsight
// tools/sintran-segment-carver/versions/L-VSX-500/re/file-system-s3fs/routines/141531-DIRST/README.md);
// it is never worked out again from a formula.
describe('Stored unreserved count', () => {
  it('files keep the stored value', () => {
    const f = withUnreserved(createFS(40000), 4986);
    f.writeFile('SYSTEM/KEEP:DATA', new Uint8Array(3000).fill(0x55));
    expect(readOnDiskUnreservedPages(f)).toBe(4986);
    f.deleteFile('SYSTEM/KEEP:DATA');
    expect(readOnDiskUnreservedPages(f)).toBe(4986);
  });

  it('lane-2 DST4 steps', () => {
    // Measured on lane 2 (SINTRAN III VSX/500 L, nd-lang tools/image/lane2-commands/DST4.cmds):
    // CREATE-USER 4986 -> 4986, GIVE-USER-SPACE 10 -> 4976, TAKE-USER-SPACE 5 -> 4981, DELETE-USER -> 4986.
    const f = withUnreserved(createFS(40000), 4986);
    expect(f.addUser('LANE2DST', 0)).toBe(true);
    expect(readOnDiskUnreservedPages(f)).toBe(4986);
    const idx = indexOf(f, 'LANE2DST');
    expect(f.updateUserQuota(idx, 10)).toBe(true);
    expect(readOnDiskUnreservedPages(f)).toBe(4976);
    expect(f.updateUserQuota(idx, 5)).toBe(true);
    expect(readOnDiskUnreservedPages(f)).toBe(4981);
    expect(f.removeUser(idx)).toBe(true);
    expect(readOnDiskUnreservedPages(f)).toBe(4986);
  });

  it('GIVE refused against the stored value (54B)', () => {
    const f = withUnreserved(createFS(40000), 5);
    expect(f.addUser('TOOBIG', 6)).toBe(false);
    expect(indexOf(f, 'TOOBIG')).toBe(-1);
    expect(readOnDiskUnreservedPages(f)).toBe(5);
    expect(f.addUser('FITS', 5)).toBe(true);
    expect(readOnDiskUnreservedPages(f)).toBe(0);
    expect(f.updateUserQuota(indexOf(f, 'FITS'), 6)).toBe(false);
    expect(readOnDiskUnreservedPages(f)).toBe(0);
  });

  it('a new user-file data page takes one (WUSER)', () => {
    const f = withUnreserved(createFS(40000), 4986);
    for (let i = 1; i <= 31; i++) expect(f.addUser('WU' + pad2(i), 0)).toBe(true);
    expect(readOnDiskUnreservedPages(f)).toBe(4986);
    expect(f.addUser('WU32', 0)).toBe(true);
    expect(indexOf(f, 'WU32')).toBe(32);
    expect(readOnDiskUnreservedPages(f)).toBe(4985);
  });

  it('a new user-file data page on an empty pool stops by name', () => {
    // No user has an unused page left to take back (docs 7a), so the stop still fires.
    const g = createFS(40000);
    expect(g.updateUserQuota(0, g.getUser(0)!.pagesUsed)).toBe(true);
    const f = withUnreserved(g, 0);
    for (let i = 1; i <= 31; i++) expect(f.addUser('WZ' + pad2(i), 0)).toBe(true);
    expect(() => f.addUser('WZ32', 0)).toThrow(/not read/);
    expect(indexOf(f, 'WZ32')).toBe(-1);
    expect(readOnDiskUnreservedPages(f)).toBe(0);
  });

  it('a new object-file data page is charged to the user (WOBJE)', () => {
    const f = withUnreserved(createFS(40000), 4986);
    expect(f.addUser('WOBUSER', 100)).toBe(true);
    expect(readOnDiskUnreservedPages(f)).toBe(4886);
    const idx = indexOf(f, 'WOBUSER');
    f.writeFile('WOBUSER/ONE:DATA', new Uint8Array(NDFS_PAGE_SIZE).fill(0x79));
    expect(readOnDiskUnreservedPages(f)).toBe(4886);
    // A second file of the same size goes in the same object-file page: the first took one page more.
    const first = f.getUser(idx)!.pagesUsed;
    f.writeFile('WOBUSER/TWO:DATA', new Uint8Array(NDFS_PAGE_SIZE).fill(0x79));
    expect(first - (f.getUser(idx)!.pagesUsed - first)).toBe(1);
    expect(readOnDiskUnreservedPages(f)).toBe(4886);
  });

  it('the object file turning sub-indexed takes two (WINDX)', () => {
    const f = withUnreserved(createFS(40000), 4986);
    for (let i = 1; i <= 64; i++) expect(f.addUser('WX' + pad2(i), 0)).toBe(true);
    expect(readOnDiskUnreservedPages(f)).toBe(4984); // users 32 and 64 each took a user-file page
    expect(indexOf(f, 'WX64')).toBe(64);
    expect(f.updateUserQuota(64, 10)).toBe(true);
    expect(readOnDiskUnreservedPages(f)).toBe(4974);
    f.writeFile('WX64/SUB:DATA', new Uint8Array(NDFS_PAGE_SIZE).fill(0x7a));
    expect(readOnDiskUnreservedPages(f)).toBe(4972);
    const first = f.getUser(64)!.pagesUsed;
    f.writeFile('WX64/TWO:DATA', new Uint8Array(NDFS_PAGE_SIZE).fill(0x7a));
    expect(first - (f.getUser(64)!.pagesUsed - first)).toBe(1); // the object-file page went to WX64
    expect(readOnDiskUnreservedPages(f)).toBe(4972);
  });

  it('a write past the reservation raises it as a GIVE-USER-SPACE (54B when short)', () => {
    let f = withUnreserved(createFS(40000), 4986);
    expect(f.addUser('RAISER', 0)).toBe(true);
    const idx = indexOf(f, 'RAISER');
    f.writeFile('RAISER/ONE:DATA', new Uint8Array(NDFS_PAGE_SIZE).fill(0x72));
    const reserved = f.getUser(idx)!.pagesReserved;
    expect(reserved).toBeGreaterThan(0);
    expect(readOnDiskUnreservedPages(f)).toBe(4986 - reserved);

    // Truly full: the count is 0 and SYSTEM has no unused reserved pages to give back.
    f = createFS(40000);
    expect(f.updateUserQuota(0, f.getUser(0)!.pagesUsed)).toBe(true);
    f = withUnreserved(f, 0);
    expect(f.addUser('RAISER', 0)).toBe(true);
    expect(() => f.writeFile('RAISER/ONE:DATA', new Uint8Array(NDFS_PAGE_SIZE).fill(0x72))).toThrow();
    expect(readOnDiskUnreservedPages(f)).toBe(0);
  });

  it('a fresh floppy copy as a non-SYSTEM user works', () => {
    // Ronny's library convenience (2026-12-21), not SINTRAN: SYSTEM's unused reserved pages go back
    // into the count first, then the user's reservation is raised from it. SINTRAN itself refuses
    // such a write (75B, CUSED 055227B-055240B).
    const f = NdfsFileSystem.createImage({ template: ImageTemplate.Floppy360KB, directoryName: 'FLOPCOPY' });
    expect(readOnDiskUnreservedPages(f)).toBe(0);
    const sysBefore = f.getUser(0)!.pagesReserved;
    expect(f.addUser('COPIER', 0)).toBe(true);
    const idx = indexOf(f, 'COPIER');
    f.writeFile('COPIER/FILE:DATA', new Uint8Array(3 * NDFS_PAGE_SIZE).fill(0x66));
    const res = f.getUser(idx)!.pagesReserved;
    expect(res).toBeGreaterThan(0);
    expect(f.getUser(0)!.pagesReserved).toBe(sysBefore - res);
    expect(readOnDiskUnreservedPages(f)).toBe(0);
    const again = new NdfsFileSystem(f.toBuffer(), true);
    expect(again.getUser(0)!.pagesReserved).toBe(sysBefore - res);
  });

  it('a new user-file page on an empty pool takes one page back from SYSTEM', () => {
    // Ronny's library convenience (2026-12-21), not SINTRAN (docs 7a).
    const f = withUnreserved(createFS(40000), 0);
    for (let i = 1; i <= 31; i++) expect(f.addUser('WT' + pad2(i), 0)).toBe(true);
    const sysBefore = f.getUser(0)!.pagesReserved;
    expect(f.addUser('WT32', 0)).toBe(true);
    expect(indexOf(f, 'WT32')).toBe(32);
    expect(f.getUser(0)!.pagesReserved).toBe(sysBefore - 1);
    expect(readOnDiskUnreservedPages(f)).toBe(0);
  });

  it('the object file turning sub-indexed on an empty pool takes its 2 pages back from SYSTEM', () => {
    // Ronny's library convenience (2026-12-21), not SINTRAN (docs 7a). The same take-back covers a new inner index page (the same check, need = 1).
    const g = createFS(40000);
    for (let i = 1; i <= 64; i++) expect(g.addUser('WY' + pad2(i), 0)).toBe(true);
    expect(indexOf(g, 'WY64')).toBe(64);
    expect(g.updateUserQuota(64, 10)).toBe(true);
    const f = withUnreserved(g, 0);
    const sysBefore = f.getUser(0)!.pagesReserved;
    f.writeFile('WY64/SUB:DATA', new Uint8Array(NDFS_PAGE_SIZE).fill(0x7a));
    expect(f.getUser(0)!.pagesReserved).toBe(sysBefore - 2);
    expect(readOnDiskUnreservedPages(f)).toBe(0);
  });

  it('on a tie in unused pages the lower user number gives first', () => {
    // Ronny's library convenience (2026-12-21), not SINTRAN (docs 7a).
    const g = createFS(40000);
    expect(g.updateUserQuota(0, g.getUser(0)!.pagesUsed)).toBe(true);
    expect(g.addUser('TIEA', 50)).toBe(true);
    expect(g.addUser('TIEB', 50)).toBe(true);
    expect(g.addUser('TIEW', 0)).toBe(true);
    const f = withUnreserved(g, 0);
    const a = indexOf(f, 'TIEA');
    const bb = indexOf(f, 'TIEB');
    const w = indexOf(f, 'TIEW');
    expect(a).toBeLessThan(bb);
    f.writeFile('TIEW/FILE:DATA', new Uint8Array(3 * NDFS_PAGE_SIZE).fill(0x74));
    const wRes = f.getUser(w)!.pagesReserved;
    expect(wRes).toBeGreaterThan(0);
    expect(f.getUser(a)!.pagesReserved).toBe(50 - wRes);
    expect(f.getUser(bb)!.pagesReserved).toBe(50);
  });

  it('a refused add-user (54B) leaves the disc byte-identical', () => {
    // The quota is checked before any page is taken back, so a refusal changes nothing.
    const f = withUnreserved(createFS(40000), 0);
    for (let i = 1; i <= 31; i++) expect(f.addUser('WR' + pad2(i), 0)).toBe(true);
    const before = new Uint8Array(f.toBuffer());
    expect(f.addUser('WR32', 1)).toBe(false);
    const after = new Uint8Array(f.toBuffer());
    expect(after.length).toBe(before.length);
    // A plain loop: toEqual on an 80 MB array takes many minutes in vitest.
    let firstDiff = -1;
    for (let i = 0; i < before.length; i++) {
      if (before[i] !== after[i]) {
        firstDiff = i;
        break;
      }
    }
    expect(firstDiff).toBe(-1);
  });

  it('a short write takes back pages from the user with the most unused', () => {
    // Ronny's library convenience (2026-12-21), not SINTRAN: when the count and SYSTEM's unused pages
    // are not enough, unused reserved pages come back from the other users, the one with the most
    // unused first. Refused only when no page on the disc is free.
    let f = createFS(40000);
    expect(f.updateUserQuota(0, f.getUser(0)!.pagesUsed)).toBe(true);
    expect(f.addUser('BIG', 100)).toBe(true);
    expect(f.addUser('SMALL', 10)).toBe(true);
    expect(f.addUser('WRITER', 0)).toBe(true);
    f = withUnreserved(f, 0);
    const big = indexOf(f, 'BIG');
    const small = indexOf(f, 'SMALL');
    const w = indexOf(f, 'WRITER');
    const bigBefore = f.getUser(big)!.pagesReserved;
    f.writeFile('WRITER/FILE:DATA', new Uint8Array(3 * NDFS_PAGE_SIZE).fill(0x77));
    const wRes = f.getUser(w)!.pagesReserved;
    expect(wRes).toBeGreaterThan(0);
    expect(f.getUser(big)!.pagesReserved).toBe(bigBefore - wRes);
    expect(f.getUser(small)!.pagesReserved).toBe(10);
    expect(readOnDiskUnreservedPages(f)).toBe(0);
  });
});
