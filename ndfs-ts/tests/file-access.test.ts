/**
 * What one user may do with a file (NdfsFileSystem.getFileAccess), as SINTRAN's GFIAC (S3FS 057771B) works it out.
 *
 * Same cases as ndfs-c tests/test_file_access.c and ndfs-py tests/test_file_access.py. Every expected answer comes from
 * a lane-2 run or a read of the carve: nd-lang docs/measurements/s3fs-vs-ndfs-c-2026-12-19.md row 76 and the sections
 * after it; NDInsight tools/sintran-segment-carver/versions/L-VSX-500/re/file-system-s3fs/routines/057771-GFIAC/README.md.
 */
import { describe, it, expect } from 'vitest';
import { NdfsFileSystem } from '../src/ndfs-filesystem.js';
import { OtherDirectoryError } from '../src/errors.js';
import { ImageTemplate } from '../src/types.js';

const DIR_IX = 3; // the directory index the tests give this pack; the rules only compare it
const FILE = 'S3A/S3-F:DATA';
const BITS: Record<string, number> = { R: 1, W: 2, A: 4, C: 8, D: 16 };

/** Rights letters as SINTRAN's access commands write them. */
function r(letters: string): number {
  let out = 0;
  for (const ch of letters) out |= BITS[ch] ?? 0;
  return out;
}

/** The access word "public,friend,own", as SET-FILE-ACCESS takes it. */
function word(pub: string, fri: string, own: string): number {
  return (r(pub) << 10) | (r(fri) << 5) | r(own);
}

function indexOf(fs: NdfsFileSystem, name: string): number {
  const u = fs.getUsers().find((x) => x.userName === name);
  if (!u) throw new Error(name);
  return u.userIndex;
}

/** Lane 2 S3AC1: owner S3A, users S3B (friend, own setting R) and S3C; S3-F:DATA in S3A. */
function pack(access: number): NdfsFileSystem {
  const fs = NdfsFileSystem.createImage({ template: ImageTemplate.Custom, customPages: 6000, directoryName: 'ACCESS' });
  for (const n of ['S3A', 'S3B', 'S3C']) fs.addUser(n, 100);
  fs.addFriend('S3A', 'S3B', 'R');
  fs.writeFile(FILE, new Uint8Array([1]));
  fs.setFileAccess(FILE, access);
  return fs;
}

function here(fs: NdfsFileSystem, user: string, field13b = 0): number {
  return fs.getFileAccess(FILE, (DIR_IX << 8) | indexOf(fs, user), null, DIR_IX, field13b);
}

function elsewhere(fs: NdfsFileSystem, name: string, indexAtHome: number): number {
  return fs.getFileAccess(FILE, ((DIR_IX + 1) << 8) | indexAtHome, name, DIR_IX, 0);
}

describe('getFileAccess (GFIAC)', () => {
  it('friend gets the friend group AND his own setting (S3AC2)', () => {
    expect(here(pack(word('RW', 'RW', 'RWACD')), 'S3B')).toBe(r('R'));
  });

  it('a user who is not a friend gets public (S3AC3)', () => {
    expect(here(pack(word('RW', 'RW', 'RWACD')), 'S3C')).toBe(r('RW'));
  });

  it('the owner gets the owner group only (S3OW1)', () => {
    expect(here(pack(word('RWA', 'RWA', 'R')), 'S3A')).toBe(r('R'));
  });

  it('SYSTEM has no bypass (S3SY2)', () => {
    expect(here(pack(word('N', 'N', 'RWACD')), 'SYSTEM')).toBe(0);
  });

  it('field 13B bit 3 cuts every group to read and common (060014B)', () => {
    const fs = pack(word('RWACD', 'RWACD', 'RWACD'));
    expect(here(fs, 'S3A', 0o002001)).toBe(r('RWACD'));
    expect(here(fs, 'S3C', 0o020401)).toBe(r('RWACD'));
    expect(here(fs, 'S3A', 0o002001 | 0o10)).toBe(r('RC'));
    expect(here(fs, 'S3B', 0o10)).toBe(r('R')); // friend setting R, then the cut
  });

  it('a user in another directory with no name stops', () => {
    const fs = pack(word('RWACD', 'RWACD', 'RWACD'));
    expect(() => fs.getFileAccess(FILE, ((DIR_IX + 1) << 8) | indexOf(fs, 'S3A'), null, DIR_IX, 0)).toThrow(
      OtherDirectoryError,
    );
  });

  it('a friend in another directory is found by his name (GUSEN, GUSEI)', () => {
    expect(elsewhere(pack(word('RW', 'RW', 'RWACD')), 'S3B', 77)).toBe(r('R'));
  });

  it('the owner name in another directory is not the owner', () => {
    const fs = pack(word('RW', 'RW', 'RWACD'));
    expect(elsewhere(fs, 'S3A', indexOf(fs, 'S3A'))).toBe(r('RW'));
  });

  it('another directory needs the exact name (COMPS)', () => {
    const fs = pack(word('RW', 'RWACD', 'RWACD'));
    expect(elsewhere(fs, 'NOBODY', 5)).toBe(r('RW'));
    expect(elsewhere(fs, 'S3', 5)).toBe(r('RW'));
    expect(elsewhere(fs, 'S3BX', 5)).toBe(r('RW'));
  });

  it('index 0 from another directory gets public (060043B-060047B)', () => {
    const fs = pack(word('N', 'RWACD', 'RWACD'));
    expect(indexOf(fs, 'SYSTEM')).toBe(0);
    fs.addFriend('S3A', 'SYSTEM', 'RWACD');
    expect(here(fs, 'SYSTEM')).toBe(r('RWACD'));
    expect(elsewhere(fs, 'SYSTEM', 0)).toBe(0);
  });

  it('a missing file is an error', () => {
    const fs = pack(word('R', 'R', 'R'));
    expect(() => fs.getFileAccess('S3A/NONE:DATA', (DIR_IX << 8) | indexOf(fs, 'S3A'), null, DIR_IX, 0)).toThrow();
  });
});
