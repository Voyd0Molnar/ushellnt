// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.
#pragma once

#include <QString>
#include <QStringList>

// The name under which a font family has all its weights.
//
// Windows' DirectWrite lists the bundled Inter twice: as "Inter Variable
// Text", the family with every weight, and as "Inter Variable", which gives
// the thinnest face for ordinary text whatever weight is asked for. Themes
// and layouts say "Inter Variable", the family's own name everywhere else.
namespace FontFaces {

inline QString whole(const QString &family, const QStringList &have)
{
    if (family.compare(QLatin1String("Inter Variable"), Qt::CaseInsensitive) == 0) {
        const QString text = QStringLiteral("Inter Variable Text");
        if (have.contains(text, Qt::CaseInsensitive))
            return text;
    }
    return family;
}

} // namespace FontFaces
