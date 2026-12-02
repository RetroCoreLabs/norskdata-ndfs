"""
Tests for ndfs.nd_time -- ND-100 timestamp packing/unpacking.

SPDX-License-Identifier: MIT
Copyright (c) 1985-2026 Ronny Hansen
RetroCore Labs - https://github.com/RetroCoreLabs
"""
import pytest
from datetime import datetime
from ndfs.nd_time import nd_time_to_date, date_to_nd_time, fit_nd_range, nd_time_now


class TestNdTimeToDate:
    def test_returns_none_for_value_0(self):
        assert nd_time_to_date(0) is None

    def test_decodes_a_known_timestamp(self):
        # Year 1985 (35 years from 1950), month 6, day 15, hour 10, min 30, sec 45
        value = (
            ((35 & 0x3F) << 26)
            | ((6 & 0x0F) << 22)
            | ((15 & 0x1F) << 17)
            | ((10 & 0x1F) << 12)
            | ((30 & 0x3F) << 6)
            | (45 & 0x3F)
        )
        dt = nd_time_to_date(value)
        assert dt is not None
        assert dt.year == 1985
        assert dt.month == 6
        assert dt.day == 15
        assert dt.hour == 10
        assert dt.minute == 30
        assert dt.second == 45


class TestDateToNdTime:
    def test_returns_0_for_none(self):
        assert date_to_nd_time(None) == 0

    def test_returns_0_for_year_before_epoch(self):
        assert date_to_nd_time(datetime(1940, 1, 1)) == 0

    def test_returns_0_for_year_beyond_range(self):
        assert date_to_nd_time(datetime(2020, 1, 1)) == 0  # 2020-1950=70 > 63


class TestNdTimeRoundTrip:
    def test_round_trips_1985_06_15_10_30_45(self):
        original = datetime(1985, 6, 15, 10, 30, 45)
        packed = date_to_nd_time(original)
        unpacked = nd_time_to_date(packed)
        assert unpacked is not None
        assert unpacked.year == 1985
        assert unpacked.month == 6
        assert unpacked.day == 15
        assert unpacked.hour == 10
        assert unpacked.minute == 30
        assert unpacked.second == 45

    def test_round_trips_1950_01_01_00_00_01(self):
        original = datetime(1950, 1, 1, 0, 0, 1)
        packed = date_to_nd_time(original)
        unpacked = nd_time_to_date(packed)
        assert unpacked.year == 1950
        assert unpacked.month == 1
        assert unpacked.day == 1
        assert unpacked.second == 1

    def test_round_trips_2013_12_31_23_59_59(self):
        original = datetime(2013, 12, 31, 23, 59, 59)
        packed = date_to_nd_time(original)
        unpacked = nd_time_to_date(packed)
        assert unpacked.year == 2013
        assert unpacked.month == 12
        assert unpacked.day == 31
        assert unpacked.hour == 23
        assert unpacked.minute == 59
        assert unpacked.second == 59


class TestFitNdRange:
    """The rule of 2026-12-02: 30 years back, fixed; before 1982 -> 1 January 1982, 00.00.00;
    the 6-bit year runs round after 2013, as SINTRAN's does. 29 February -> the 28th."""

    @pytest.mark.parametrize("given, want", [
        ((2026, 11, 7), (1996, 11, 7)),
        ((2014, 1, 1), (1984, 1, 1)),
        ((2013, 12, 31), (1983, 12, 31)),  # moved too: no range is left alone
        ((2012, 1, 1), (1982, 1, 1)),  # the first that is not before 1982
        ((2031, 1, 1), (2001, 1, 1)),  # on past 2000
        ((2043, 12, 31), (2013, 12, 31)),  # the last year that fits
        ((2044, 1, 1), (1950, 1, 1)),  # 2014 is 1950
        ((2050, 6, 15), (1956, 6, 15)),
        ((2028, 2, 29), (1998, 2, 28)),  # 1998 has no 29 February
        ((2044, 2, 29), (1950, 2, 28)),
    ])
    def test_fit(self, given, want):
        got = fit_nd_range(datetime(*given, 13, 45, 30))
        assert got == datetime(*want, 13, 45, 30)

    @pytest.mark.parametrize("given", [(2011, 12, 31), (1996, 5, 3), (1800, 3, 2)])
    def test_before_1982(self, given):
        assert fit_nd_range(datetime(*given, 13, 45, 30)) == datetime(1982, 1, 1)

    def test_now_is_in_range(self):
        raw = nd_time_now()
        assert raw != 0
        assert 1950 <= nd_time_to_date(raw).year <= 2013
