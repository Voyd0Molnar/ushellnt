// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QtGlobal>

// Waits for a condition on a slow machine: USHELLNT_TEST_SLOW=3 (ctest sets it
// from USHELLNT_TEST_TIMEOUT_SCALE, see cmake/UShellNTTests.cmake) makes them
// three times longer. Only waits: what a test checks stays the same, and a
// check that passes returns as soon as it does.
//
//     QTRY_VERIFY_WITH_TIMEOUT(services()->allAvailable(), TestTime::ms(20000));
//
// QTRY_* without a timeout get it through testtime.cpp, linked into every
// tst_ program - from Qt 6.9 on (QTest::defaultTryTimeout). Qt 6.8, the one
// the Windows build ships, has no such knob: there this header gives the
// QTRY_* macros without a timeout the scaled 5 s instead, so a test that uses
// them includes it (tools/check-sources.py checks).
namespace TestTime {

inline int scale()
{
    static const int s = qMax(1, qEnvironmentVariableIntValue("USHELLNT_TEST_SLOW"));
    return s;
}

inline int ms(int base)
{
    return base * scale();
}

} // namespace TestTime

#if QT_VERSION < QT_VERSION_CHECK(6, 9, 0)
#  include <QTest>
// Qt 6.8 waits 5 s here whatever USHELLNT_TEST_SLOW says: the same waits
// through the _WITH_TIMEOUT forms (all in Qt 6.4 and later), scaled.
#  undef QTRY_VERIFY
#  undef QTRY_VERIFY2
#  undef QTRY_COMPARE
#  undef QTRY_COMPARE_EQ
#  undef QTRY_COMPARE_NE
#  undef QTRY_COMPARE_LT
#  undef QTRY_COMPARE_LE
#  undef QTRY_COMPARE_GT
#  undef QTRY_COMPARE_GE
#  define QTRY_VERIFY(expr) QTRY_VERIFY_WITH_TIMEOUT(expr, TestTime::ms(5000))
#  define QTRY_VERIFY2(expr, messageExpression) \
      QTRY_VERIFY2_WITH_TIMEOUT(expr, messageExpression, TestTime::ms(5000))
#  define QTRY_COMPARE(expr, expected) QTRY_COMPARE_WITH_TIMEOUT(expr, expected, TestTime::ms(5000))
#  define QTRY_COMPARE_EQ(left, right) QTRY_COMPARE_EQ_WITH_TIMEOUT(left, right, TestTime::ms(5000))
#  define QTRY_COMPARE_NE(left, right) QTRY_COMPARE_NE_WITH_TIMEOUT(left, right, TestTime::ms(5000))
#  define QTRY_COMPARE_LT(left, right) QTRY_COMPARE_LT_WITH_TIMEOUT(left, right, TestTime::ms(5000))
#  define QTRY_COMPARE_LE(left, right) QTRY_COMPARE_LE_WITH_TIMEOUT(left, right, TestTime::ms(5000))
#  define QTRY_COMPARE_GT(left, right) QTRY_COMPARE_GT_WITH_TIMEOUT(left, right, TestTime::ms(5000))
#  define QTRY_COMPARE_GE(left, right) QTRY_COMPARE_GE_WITH_TIMEOUT(left, right, TestTime::ms(5000))
#endif
