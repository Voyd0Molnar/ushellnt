// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Linked into every tst_ program (cmake/UShellNTTests.cmake): the 5 s that
// QTRY_VERIFY and QTRY_COMPARE wait without a timeout of their own, times
// USHELLNT_TEST_SLOW.

#include "testtime.h"

#include <QTest>

#include <chrono>

namespace {

[[maybe_unused]] const bool g_scaled = [] {
// QTest::defaultTryTimeout is newer than Qt 6.8 (not in 6.8.3); there
// testtime.h scales the QTRY_* macros without a timeout instead.
#if QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)
    if (TestTime::scale() > 1)
        QTest::defaultTryTimeout.store(std::chrono::milliseconds(TestTime::ms(5000)), std::memory_order_relaxed);
#endif
    return true;
}();

} // namespace
