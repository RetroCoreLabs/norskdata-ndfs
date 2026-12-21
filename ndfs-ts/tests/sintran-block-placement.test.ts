/**
 * Object blocks where SINTRAN puts them, file numbers from the position, and files the old placement wrote.
 *
 * Measured on lane 2 of nd-lang and read in the SINTRAN L carve (docs/NDFS-OBJECT-BLOCKS-SPEC.md 6.1):
 * - block b of user u is object-file pages b*2048 + u*8 .. +7 (OBG7, OBG13 on L; OBGK1 on K, nd-lang 8b9885d22;
 *   ROBJE 055607B-055611B, FINDX, COBJE 061502B use this fixed formula and move no block);
 * - a block-1 file the old rule put in group 1 (page 512..) is not seen by SINTRAN K (OBGK2, nd-lang bd9474b78);
 * - the file number is block*256 + entry with the block from the position: F512 stays FILE 512 after every
 *   block-1 file is deleted (S3FN1-S3FN2, nd-lang 0eaab2174);
 * - create writes word 16B := block << 12 (OBG7: F162, the first file of block 1, = 010000B);
 * - a new object page is charged to the file's user (row 27) and given back when a delete leaves it empty
 *   (row 29); an index page under the sub-index is an INDEXED pointer (row 31). Rows: nd-lang
 *   docs/measurements/s3fs-vs-ndfs-c-2026-12-19.md.
 * Same cases as ndfs-c tests/test_object_blocks.c and ndfs-py tests/test_sintran_block_placement.py.
 */
import { describe, it, expect } from 'vitest';
import { NdfsFileSystem } from '../src/ndfs-filesystem.js';
import { BlockPointer } from '../src/block-pointer.js';
import { computeFileNumber, computeFileNumberKRecord, ObjectEntry, FT_INDEXED } from '../src/object-entry.js';
import { ImageTemplate, PointerType } from '../src/types.js';

const FILES = 256;
const OLD_WAY_DATA = new TextEncoder().encode('PLACED THE OLD WAY\0');

function makeFs(pages = 6000, name = 'PLACE'): NdfsFileSystem {
  return NdfsFileSystem.createImage({ template: ImageTemplate.Custom, customPages: pages, directoryName: name });
}

function put(fs: NdfsFileSystem, n: number, user = 'SYSTEM', prefix = 'F', data = new Uint8Array([0x41])): void {
  fs.writeFile(`${user}/${prefix}${String(n).padStart(4, '0')}:DATA`, data);
}

function entry(fs: NdfsFileSystem, name: string, user = 'SYSTEM'): ObjectEntry | undefined {
  return fs.getObjectEntries().find((e) => e.fullName === name && e.userName === user);
}

function pageOf(fs: NdfsFileSystem, name: string, user = 'SYSTEM'): number {
  const e = entry(fs, name, user);
  return e ? Math.floor(e.objectIndex / 32) : -1;
}

function reopen(fs: NdfsFileSystem, readOnly = false): NdfsFileSystem {
  return new NdfsFileSystem(fs.toBuffer().slice(), readOnly);
}

function system(fs: NdfsFileSystem) {
  return fs.getUsers()[0];
}

function blockOnePack(): NdfsFileSystem {
  const fs = makeFs();
  fs.giveObjectBlocks('SYSTEM', 3);
  for (let i = 0; i <= FILES; i++) put(fs, i);
  return fs;
}

function oldWayFs(): NdfsFileSystem {
  const fs = makeFs(6000, 'OLDW');
  fs.setObjectBlockPlacement('k_record');
  fs.giveObjectBlocks('SYSTEM', 1);
  for (let i = 0; i < FILES; i++) put(fs, i);
  fs.writeFile('SYSTEM/F0256:DATA', OLD_WAY_DATA);
  expect(pageOf(fs, 'F0256:DATA')).toBe(512);
  return reopen(fs);
}

describe('SINTRAN block placement - file numbers', () => {
  it('numbers by the measured rule', () => {
    expect(computeFileNumber(0, 0)).toBe(0);
    expect(computeFileNumber(7 * 32 + 30, 0)).toBe(254);
    expect(computeFileNumber(2048 * 32, 0)).toBe(256);
    expect(computeFileNumber(2112 * 32 + 19, 8)).toBe(275);
    expect(computeFileNumber(8 * 32, 1)).toBe(0);
    expect(computeFileNumber(2040 * 32, 255)).toBe(0);
    expect(computeFileNumber((15 * 2048 + 2040 + 7) * 32 + 31, 255)).toBe(4095);
    expect(computeFileNumber(64 * 8 * 32, 64)).toBe(0);
    expect(computeFileNumber(8 * 32, 2)).toBeLessThan(0);
    expect(computeFileNumber(18483, 8)).toBeLessThan(0);
    expect(computeFileNumberKRecord(18483, 8)).toBe(307);
  });

  it('keeps the number of a file above an empty block (S3FN1-S3FN2)', () => {
    const fs = makeFs();
    fs.giveObjectBlocks('SYSTEM', 2);
    for (let i = 0; i <= 2 * FILES; i++) put(fs, i);
    for (let i = FILES; i < 2 * FILES; i++) fs.deleteFile(`SYSTEM/F${String(i).padStart(4, '0')}:DATA`);
    expect(entry(fs, 'F0512:DATA')!.fileNumber).toBe(512);
    const fs2 = reopen(fs, true);
    expect(entry(fs2, 'F0512:DATA')!.fileNumber).toBe(512);
    expect(entry(fs2, 'F0255:DATA')!.fileNumber).toBe(255);
  });
});

describe('SINTRAN block placement - where blocks go', () => {
  it('puts block 1 of user 0 at page 2048', () => {
    const fs = blockOnePack();
    expect(pageOf(fs, 'F0000:DATA')).toBe(0);
    expect(pageOf(fs, 'F0256:DATA')).toBe(2048);
  });

  it('puts block 1 of user 8 at page 2112', () => {
    const fs = makeFs(20000);
    // Only USR8 writes; the pool cannot give every user 2000 (GIVE-USER-SPACE 54B).
    for (let i = 1; i <= 8; i++) fs.addUser(`USR${i}`, i === 8 ? 2000 : 0);
    expect(fs.getUser(8)!.userName).toBe('USR8');
    fs.giveObjectBlocks('USR8', 1);
    for (let i = 0; i <= FILES; i++) put(fs, i, 'USR8', 'G');
    expect(pageOf(fs, 'G0000:DATA', 'USR8')).toBe(64);
    expect(pageOf(fs, 'G0256:DATA', 'USR8')).toBe(2112);
  });

  it('puts block 1 of user 255 at page 4088', () => {
    const fs = makeFs(30000);
    // Only U255 writes; the pool cannot give every user 600 (GIVE-USER-SPACE 54B).
    for (let i = 1; i < 256; i++) fs.addUser(`U${i}`, i === 255 ? 600 : 0);
    expect(fs.getUser(255)!.userName).toBe('U255');
    fs.giveObjectBlocks('U255', 1);
    for (let i = 0; i <= FILES; i++) put(fs, i, 'U255', 'H');
    expect(pageOf(fs, 'H0000:DATA', 'U255')).toBe(2040);
    expect(pageOf(fs, 'H0256:DATA', 'U255')).toBe(4088);
  });

  it('puts block 15 at page 30720', () => {
    const fs = makeFs(20000);
    fs.giveObjectBlocks('SYSTEM', 15);
    for (let i = 0; i <= 15 * FILES; i++) put(fs, i);
    const e = entry(fs, 'F3840:DATA')!;
    expect(Math.floor(e.objectIndex / 32)).toBe(30720);
    expect(e.fileNumber).toBe(3840);
    expect(e.fileTypeFlags >> 12).toBe(15);
    expect(e.fileType).toBe(0);
    expect(e.sintranCannotSee).toBe(false);
  }, 120000);

  it('keeps the old rule as an option', () => {
    const fs = makeFs();
    fs.setObjectBlockPlacement('k_record');
    fs.giveObjectBlocks('SYSTEM', 1);
    for (let i = 0; i <= FILES; i++) put(fs, i);
    expect(pageOf(fs, 'F0256:DATA')).toBe(512);
  });

  it('writes the block into word 16B (bytes 28-29)', () => {
    // Word 16B is octal: word 14 = bytes 28-29 (file_type_flags). Read raw 2026-12-20: on the OBGK1 disc SINTRAN K
    // made KF003 (file 254) with word 16B = 0 and KF004 (file 256, first of block 1) with 010000B; on BIGDISK0-K-100
    // BIGMAN F0250 = 000020B and F0500 (FILE 307) = 010020B. Bytes 32-33 are 0 in all four. Lane 2 OBG7 (L) gives the
    // same 010000B for F162.
    const fs = blockOnePack();
    const e255 = entry(fs, 'F0255:DATA')!;
    const e256 = entry(fs, 'F0256:DATA')!;
    expect(e255.fileTypeFlags >> 12).toBe(0);
    expect(e255.diskObjectIndex & 0xff).toBe(0xff);
    expect(e256.fileTypeFlags >> 12).toBe(1);
    expect(e256.fileTypeFlags & 0x0fff).toBe(FT_INDEXED);
    expect(e256.fileType).toBe(0);
    expect(e256.diskObjectIndex & 0xff).toBe(0);
    expect(e256.fileTypeAsText).toBe('DATA');
    fs.writeFile('SYSTEM/F0256:DATA', new Uint8Array([0x41, 0x47])); // writing it again keeps the block
    expect(entry(fs, 'F0256:DATA')!.fileTypeFlags).toBe((1 << 12) | FT_INDEXED);
  });
});

describe('SINTRAN block placement - object pages', () => {
  it('charges block 1 object page to the file user and gives it back (rows 27, 29)', () => {
    const fs = makeFs();
    fs.giveObjectBlocks('SYSTEM', 3);
    for (let i = 0; i < FILES; i++) put(fs, i);
    const uA = system(fs).pagesUsed;
    put(fs, FILES);
    const fB = fs.getFreePages();
    const uB = system(fs).pagesUsed;
    fs.deleteFile('SYSTEM/F0010:DATA');
    const fC = fs.getFreePages();
    const uC = system(fs).pagesUsed;
    const c = fC - fB;
    expect(c).toBeGreaterThanOrEqual(1);
    expect(uB - c).toBe(uC);
    expect(uA + c + 1).toBe(uB);
    fs.deleteFile('SYSTEM/F0256:DATA');
    expect(fs.getFreePages()).toBe(fC + c + 1);
    expect(system(fs).pagesUsed).toBe(uC - (c + 1));
  });

  it('links index pages under the sub-index as indexed (row 31)', () => {
    const fs = blockOnePack();
    const mb = fs.getMasterBlock();
    expect(mb.objectFilePointer!.type).toBe(PointerType.SubIndexed);
    const sub = fs.readDiskPage(mb.objectFilePointer!.blockId);
    let linked = 0;
    for (let k = 0; k < 512; k++) {
      const q = BlockPointer.fromBytes(sub, k * 4);
      if (!q.isValid()) continue;
      linked++;
      expect(q.type).toBe(PointerType.Indexed);
      expect(sub[k * 4]).toBe(0x40);
    }
    expect(linked).toBeGreaterThanOrEqual(2);
  });

  it('counts block 1 object page in the quota', () => {
    const fs = blockOnePack();
    expect((fs as unknown as { countUserObjectPages(u: number): number }).countUserObjectPages(0)).toBe(9);
  });
});

describe('SINTRAN block placement - files the old placement wrote', () => {
  it('lists, reads and marks them', () => {
    const fs = oldWayFs();
    const e = entry(fs, 'F0256:DATA')!;
    expect(e.sintranCannotSee).toBe(true);
    expect(e.fileNumber).toBe(256);
    expect(entry(fs, 'F0000:DATA')!.sintranCannotSee).toBe(false);
    expect(Array.from(fs.readFile('SYSTEM/F0256:DATA'))).toEqual(Array.from(OLD_WAY_DATA));
  });

  it('moves them where SINTRAN looks, data kept', () => {
    const fs = oldWayFs();
    expect(fs.moveFilesSintranCannotSee().length).toBe(1);
    const fs2 = reopen(fs);
    const e = entry(fs2, 'F0256:DATA')!;
    expect(e.objectIndex).toBe(2048 * 32);
    expect(e.sintranCannotSee).toBe(false);
    expect(computeFileNumber(e.objectIndex, 0)).toBe(256);
    expect(e.fileTypeFlags >> 12).toBe(1);
    expect(Array.from(fs2.readFile('SYSTEM/F0256:DATA'))).toEqual(Array.from(OLD_WAY_DATA));
    expect(fs2.moveFilesSintranCannotSee().length).toBe(0);
    expect(system(fs2).pagesUsed).toBe(system(fs).pagesUsed);
  });

  it('takes the next free entry when a new file has its number', () => {
    const fs = oldWayFs();
    fs.writeFile('SYSTEM/NEWONE:DATA', new Uint8Array([0x42]));
    const n = entry(fs, 'NEWONE:DATA')!;
    expect(n.objectIndex).toBe(2048 * 32);
    expect(n.fileNumber).toBe(256);
    expect(n.sintranCannotSee).toBe(false);
    fs.moveFilesSintranCannotSee();
    const e = entry(fs, 'F0256:DATA')!;
    expect(e.objectIndex).toBe(2048 * 32 + 1);
    expect(computeFileNumber(e.objectIndex, 0)).toBe(257);
    expect(Array.from(fs.readFile('SYSTEM/F0256:DATA'))).toEqual(Array.from(OLD_WAY_DATA));
    expect(entry(fs, 'NEWONE:DATA')!.objectIndex).toBe(2048 * 32);
  });
});
