/**
 * ND-100 timestamp format: 32-bit packed date/time.
 *
 * Bits 31-26: year (0-63, add 1950 for calendar year)
 * Bits 25-22: month (1-12)
 * Bits 21-17: day (1-31)
 * Bits 16-12: hour (0-23)
 * Bits 11-6:  minute (0-59)
 * Bits 5-0:   second (0-59)
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 1985-2026 Ronny Hansen
 * RetroCore Labs - https://github.com/RetroCoreLabs
 */

/** ND epoch year. */
const ND_EPOCH = 1950;

/** Last year the 6-bit year field holds. */
const ND_MAX_YEAR = 2013;

/** Years in the 6-bit year field. */
const ND_YEAR_COUNT = 64;

/** A host date is this many years back in SINTRAN, and never before the first year. */
const ND_YEARS_BACK = 30;
const ND_FIRST_HOST_YEAR = 1982;

function isLeapYear(year: number): boolean {
  return (year % 4 === 0 && year % 100 !== 0) || year % 400 === 0;
}

/**
 * The SINTRAN date of a host date.
 *
 * The year field has 6 bits, so today's date does not fit. The rule
 * (2026-12-02, the same in ndmonlib, nd100x and RetroIO): 30 years back, fixed,
 * so 2026-11-07 is 1996-11-07. 29 February becomes 28 February when the new
 * year has no 29 February. A host date before 2012 would fall before 1982 and
 * becomes 1 January 1982, 00:00:00. The year field runs to 2013 (host 2043)
 * and then round, as SINTRAN's does: 2014 is stored as 1950.
 * Every date is moved, also one that would fit as it is; a date already in
 * SINTRAN's form must not be given to this function. Local time, as
 * dateToNdTime reads it. Returns a new Date; the argument is not changed.
 */
export function fitNdRange(date: Date): Date {
  let year = date.getFullYear() - ND_YEARS_BACK;
  if (year < ND_FIRST_HOST_YEAR) return new Date(ND_FIRST_HOST_YEAR, 0, 1);
  let day = date.getDate();
  if (date.getMonth() === 1 && day === 29 && !isLeapYear(year)) day = 28;
  while (year > ND_MAX_YEAR) year -= ND_YEAR_COUNT;
  return new Date(
    year,
    date.getMonth(),
    day,
    date.getHours(),
    date.getMinutes(),
    date.getSeconds(),
  );
}

/**
 * The host's local time now, made a SINTRAN date with fitNdRange and packed.
 * This is what the writers stamp on a file they create or write.
 */
export function ndTimeNow(): number {
  return dateToNdTime(fitNdRange(new Date()));
}

/**
 * Unpack a 32-bit ND timestamp to a Date, or null if the value is 0.
 */
export function ndTimeToDate(value: number): Date | null {
  if (value === 0) return null;

  const year = ((value >>> 26) & 0x3f) + ND_EPOCH;
  const month = (value >>> 22) & 0x0f;
  const day = (value >>> 17) & 0x1f;
  const hour = (value >>> 12) & 0x1f;
  const minute = (value >>> 6) & 0x3f;
  const second = value & 0x3f;

  return new Date(year, month - 1, day, hour, minute, second);
}

/**
 * Pack a Date into a 32-bit ND timestamp.
 * Returns 0 for null input.
 */
export function dateToNdTime(date: Date | null): number {
  if (date === null) return 0;

  const year = date.getFullYear() - ND_EPOCH;
  if (year < 0 || year > 63) return 0;

  return (
    (((year & 0x3f) << 26) |
      (((date.getMonth() + 1) & 0x0f) << 22) |
      ((date.getDate() & 0x1f) << 17) |
      ((date.getHours() & 0x1f) << 12) |
      ((date.getMinutes() & 0x3f) << 6) |
      (date.getSeconds() & 0x3f)) >>>
    0
  );
}
