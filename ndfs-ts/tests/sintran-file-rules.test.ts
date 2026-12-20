/**
 * TAKE-OBJECT-BLOCKS, deleting an open file and strict quota, as SINTRAN does them.
 *
 * Rows of nd-lang docs/measurements/s3fs-vs-ndfs-c-2026-12-19.md; same cases as ndfs-c (983534e, 4132988, bff2600)
 * and ndfs-py tests/test_sintran_file_rules.py:
 * - TAKE-OBJECT-BLOCKS (TAOBL/GIOBL, S3FS 145064B-145153B; lane 2 OBG5, OBG6): below one block is error 174B; while the
 *   allocated count is above the new maximum the top allocated block must be empty, else 052B (USER HAS FILES) and
 *   nothing is written; empty blocks lower the allocated count.
 * - Row 57: DLOBJ (S3FS 064146B) refuses to delete a file whose current open count (bytes 36-37) is not 0, error 105B.
 * - Row 45: SINTRAN refuses a write past the user's reserved pages, error 75B (CUSED, S3FS 055227B-055240B). The default
 *   raises the reservation (host tools rely on it, Ronny 2026-12-19); strict mode refuses like SINTRAN.
 */
import { describe, it, expect } from 'vitest';
import { NdfsFileSystem } from '../src/ndfs-filesystem.js';
import { FileOpenError, ObjectBlocksInUseError, QuotaError } from '../src/errors.js';
import { ObjectEntry } from '../src/object-entry.js';
import { ImageTemplate } from '../src/types.js';

const FILES = 256;

function makeFs(pages = 6000): NdfsFileSystem {
  return NdfsFileSystem.createImage({ template: ImageTemplate.Custom, customPages: pages, directoryName: 'RULES' });
}

function put(fs: NdfsFileSystem, n: number, user = 'SYSTEM'): void {
  fs.writeFile(`${user}/F${String(n).padStart(4, '0')}:DATA`, new Uint8Array([0x41]));
}

function entry(fs: NdfsFileSystem, name: string, user = 'SYSTEM'): ObjectEntry | undefined {
  return fs.getObjectEntries().find((e) => e.fullName === name && e.userName === user);
}

function reopen(fs: NdfsFileSystem): NdfsFileSystem {
  return new NdfsFileSystem(fs.toBuffer().slice());
}

describe('TAKE-OBJECT-BLOCKS as SINTRAN does it', () => {
  it('refuses below one block', () => {
    const fs = makeFs();
    fs.giveObjectBlocks('SYSTEM', 1);
    expect(() => fs.takeObjectBlocks('SYSTEM', 2)).toThrow();
    expect(fs.getUsers()[0].maxObjectBlocks).toBe(2);
  });

  it('drops empty blocks and lowers the allocated count (OBG6)', () => {
    const fs = makeFs();
    fs.giveObjectBlocks('SYSTEM', 3);
    for (let i = 0; i <= FILES; i++) put(fs, i);
    expect(fs.getUsers()[0].allocatedObjectBlocks).toBe(2);
    fs.deleteFile('SYSTEM/F0256:DATA');
    expect(fs.takeObjectBlocks('SYSTEM', 3)).toBe(1);
    expect(fs.getUsers()[0].maxObjectBlocks).toBe(1);
    expect(fs.getUsers()[0].allocatedObjectBlocks).toBe(1);
    const fs2 = reopen(fs);
    expect(fs2.getUsers()[0].maxObjectBlocks).toBe(1);
    expect(fs2.getUsers()[0].allocatedObjectBlocks).toBe(1);
  });

  it('refuses a block that holds files', () => {
    const fs = makeFs();
    fs.giveObjectBlocks('SYSTEM', 3);
    for (let i = 0; i <= FILES; i++) put(fs, i);
    expect(() => fs.takeObjectBlocks('SYSTEM', 3)).toThrow(ObjectBlocksInUseError);
    expect(fs.getUsers()[0].maxObjectBlocks).toBe(4);
    expect(fs.getUsers()[0].allocatedObjectBlocks).toBe(2);
  });

  it('refuses when a higher block holds files over an empty one', () => {
    // Files in blocks 0 and 2, block 1 emptied: lowering to 2 blocks reaches block 2 first, which holds F0512.
    const fs = makeFs();
    fs.giveObjectBlocks('SYSTEM', 3);
    for (let i = 0; i <= 2 * FILES; i++) put(fs, i);
    for (let i = FILES; i < 2 * FILES; i++) fs.deleteFile(`SYSTEM/F${String(i).padStart(4, '0')}:DATA`);
    expect(() => fs.takeObjectBlocks('SYSTEM', 2)).toThrow(ObjectBlocksInUseError);
    expect(fs.getUsers()[0].maxObjectBlocks).toBe(4);
    expect(entry(fs, 'F0512:DATA')!.fileNumber).toBe(512);
  });
});

describe('deleting an open file (row 57)', () => {
  it('is refused and changes nothing', () => {
    const fs = makeFs();
    const data = new TextEncoder().encode('STILL HERE');
    fs.writeFile('SYSTEM/OPEN1:DATA', data);
    const e = entry(fs, 'OPEN1:DATA')!;
    e.currentOpenCount = 1; // as SINTRAN leaves an open file on the disc; set up through the page writer
    (fs as unknown as { writeObjectPage(i: number): void }).writeObjectPage(e.objectIndex);
    const fs2 = reopen(fs);
    expect(entry(fs2, 'OPEN1:DATA')!.currentOpenCount).toBe(1);
    const freeBefore = fs2.getFreePages();
    expect(() => fs2.deleteFile('SYSTEM/OPEN1:DATA')).toThrow(FileOpenError);
    expect(Array.from(fs2.readFile('SYSTEM/OPEN1:DATA'))).toEqual(Array.from(data));
    expect(fs2.getFreePages()).toBe(freeBefore);
  });
});

describe('strict quota (row 45)', () => {
  it('refuses past the reservation and changes nothing', () => {
    const fs = makeFs();
    expect(fs.addUser('ALPHA', 10)).toBe(true);
    fs.setStrictQuota(true);
    fs.writeFile('ALPHA/SMALL:DATA', new Uint8Array(1024).fill(0x53));
    const a = fs.getUser(1)!;
    const before = [a.pagesUsed, a.pagesReserved, fs.getFreePages()];
    expect(() => fs.writeFile('ALPHA/BIG:DATA', new Uint8Array(11 * 2048).fill(0x42))).toThrow(QuotaError);
    expect(() => fs.writeFile('ALPHA/SMALL:DATA', new Uint8Array(11 * 2048).fill(0x47))).toThrow(QuotaError);
    expect(() => fs.createContiguousFile('ALPHA/RUN:DATA', 11)).toThrow(QuotaError);
    const b = fs.getUser(1)!;
    expect([b.pagesUsed, b.pagesReserved, fs.getFreePages()]).toEqual(before);
    expect(Array.from(fs.readFile('ALPHA/SMALL:DATA'))).toEqual(Array.from(new Uint8Array(1024).fill(0x53)));
    expect(entry(fs, 'BIG:DATA', 'ALPHA')).toBeUndefined();
  });

  it('by default still grows the reservation', () => {
    const fs = makeFs();
    expect(fs.addUser('ALPHA', 10)).toBe(true);
    fs.writeFile('ALPHA/BIG:DATA', new Uint8Array(11 * 2048).fill(0x42));
    expect(fs.getUser(1)!.pagesReserved).toBeGreaterThan(10);
  });
});
