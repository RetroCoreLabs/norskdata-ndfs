"""
ND-100 timestamp format: 32-bit packed date/time.

Bits 31-26: year (0-63, add 1950 for calendar year)
Bits 25-22: month (1-12)
Bits 21-17: day (1-31)
Bits 16-12: hour (0-23)
Bits 11-6:  minute (0-59)
Bits 5-0:   second (0-59)

SPDX-License-Identifier: MIT
Copyright (c) 1985-2026 Ronny Hansen
RetroCore Labs - https://github.com/RetroCoreLabs
"""
from __future__ import annotations

import calendar
from datetime import datetime
from typing import Optional

# ND epoch year.
ND_EPOCH: int = 1950

# Last year the 6-bit year field holds.
ND_MAX_YEAR: int = 2013

# Years in the 6-bit year field.
ND_YEAR_COUNT: int = 64

# A host date is this many years back in SINTRAN, and never before the first year.
ND_YEARS_BACK: int = 30
ND_FIRST_HOST_YEAR: int = 1982


def fit_nd_range(dt: datetime) -> datetime:
    """The SINTRAN date of a host date.

    The year field has 6 bits, so today's date does not fit. The rule
    (2026-12-02, the same in ndmonlib, nd100x and RetroIO): 30 years back,
    fixed, so 2026-11-07 is 1996-11-07. 29 February becomes 28 February when
    the new year has no 29 February. A host date before 2012 would fall before
    1982 and becomes 1 January 1982, 00:00:00. The year field runs to 2013
    (host 2043) and then round, as SINTRAN's does: 2014 is stored as 1950.
    Every date is moved, also one that would fit as it is; a date already in
    SINTRAN's form must not be given to this function.
    """
    year = dt.year - ND_YEARS_BACK
    if year < ND_FIRST_HOST_YEAR:
        return dt.replace(year=ND_FIRST_HOST_YEAR, month=1, day=1,
                          hour=0, minute=0, second=0, microsecond=0)
    day = dt.day
    if dt.month == 2 and day == 29 and not calendar.isleap(year):
        day = 28
    while year > ND_MAX_YEAR:
        year -= ND_YEAR_COUNT
    return dt.replace(year=year, day=day)


def nd_time_now() -> int:
    """The host's local time now, made a SINTRAN date with fit_nd_range and
    packed. This is what the writers stamp on a file they create or write."""
    return date_to_nd_time(fit_nd_range(datetime.now()))


def nd_time_to_date(value: int) -> Optional[datetime]:
    """Unpack a 32-bit ND timestamp to a datetime, or None if the value is 0."""
    if value == 0:
        return None

    year = ((value >> 26) & 0x3F) + ND_EPOCH
    month = (value >> 22) & 0x0F
    day = (value >> 17) & 0x1F
    hour = (value >> 12) & 0x1F
    minute = (value >> 6) & 0x3F
    second = value & 0x3F

    return datetime(year, month, day, hour, minute, second)


def date_to_nd_time(dt: Optional[datetime]) -> int:
    """Pack a datetime into a 32-bit ND timestamp. Returns 0 for None input."""
    if dt is None:
        return 0

    year = dt.year - ND_EPOCH
    if year < 0 or year > 63:
        return 0

    return (
        ((year & 0x3F) << 26)
        | ((dt.month & 0x0F) << 22)
        | ((dt.day & 0x1F) << 17)
        | ((dt.hour & 0x1F) << 12)
        | ((dt.minute & 0x3F) << 6)
        | (dt.second & 0x3F)
    ) & 0xFFFFFFFF
