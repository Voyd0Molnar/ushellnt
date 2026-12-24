// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

// A provider's list model written again on every look without sending what
// did not change (docs/power.md): Qt Remote Objects sends every
// dataChanged, rowsInserted and model reset to the core, and a new item in
// place of an equal one is still a change. A property set to the value it
// has sends nothing already (the generated SimpleSource setters compare).
//
//   UShellNT::ModelRows::resize(model, rows.size());
//   for (int i = 0; i < rows.size(); ++i)
//       UShellNT::ModelRows::set(model, i, {{Qt::UserRole + 1, rows[i].path}, ...});

#include <QStandardItemModel>
#include <QVariant>

#include <initializer_list>
#include <utility>

namespace UShellNT {

namespace ModelRows {

// Rows added at the end or taken from it, the others kept.
inline void resize(QStandardItemModel &model, int rows)
{
    if (model.rowCount() > rows)
        model.removeRows(rows, model.rowCount() - rows);
    else if (model.rowCount() < rows)
        model.setRowCount(rows);
}

// Sets the roles of row `row` (column 0); only the ones that differ are
// written, so an unchanged row sends nothing. Returns whether any changed.
inline bool set(QStandardItemModel &model, int row, std::initializer_list<std::pair<int, QVariant>> roles)
{
    QStandardItem *item = model.item(row);
    if (!item) {
        item = new QStandardItem;
        for (const auto &r : roles)
            item->setData(r.second, r.first);
        model.setItem(row, item);
        return true;
    }
    bool changed = false;
    for (const auto &r : roles) {
        if (item->data(r.first) != r.second) {
            item->setData(r.second, r.first);
            changed = true;
        }
    }
    return changed;
}

} // namespace ModelRows

} // namespace UShellNT
