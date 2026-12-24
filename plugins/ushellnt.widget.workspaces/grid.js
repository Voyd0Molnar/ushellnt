// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// The workspace grid (ROADMAP "Experimental"): workspaces 0 … count-1 laid
// out in rows of `columns`, left to right, top to bottom - 2 columns and 5
// workspaces are two full rows and one with a single cell. `columns` 0 is
// no grid: one row, as the bar shows them. Plain functions of their
// arguments (no Qt), so tst_workspaces runs them in a bare QJSEngine too.
.pragma library

// The grid's rows for `count` workspaces (at least 1 while there is one).
function rows(count, columns) {
    if (count <= 0)
        return 0
    return columns > 0 ? Math.ceil(count / columns) : 1
}

// Where workspace `index` sits: { row, column }.
function cell(index, columns) {
    if (columns <= 0)
        return { row: 0, column: index }
    return { row: Math.floor(index / columns), column: index % columns }
}

// The workspace at `row`, `column`, or -1 where the grid has none (past
// the end of a short last row, or outside the grid).
function at(row, column, count, columns) {
    if (columns <= 0)
        return row === 0 && column >= 0 && column < count ? column : -1
    if (row < 0 || column < 0 || column >= columns)
        return -1
    const i = row * columns + column
    return i < count ? i : -1
}

// The workspace one step from `index` in `direction` ("left", "right",
// "up", "down"). With `wrap`, a step off an edge comes back on the other
// side of the same row or column (right from the last column: the first;
// down from the bottom: the top); without, it stays where it is. Without a
// grid (columns 0) left and up are the previous one, right and down the
// next, and wrap goes from the last to the first and back.
function neighbour(index, direction, count, columns, wrap) {
    if (count <= 0 || index < 0 || index >= count)
        return -1
    if (columns <= 0) {
        const delta = direction === "left" || direction === "up" ? -1 : 1
        const next = index + delta
        if (next >= 0 && next < count)
            return next
        return wrap ? (next + count) % count : index
    }
    const c = cell(index, columns)
    const lastRow = rows(count, columns) - 1
    if (direction === "left" || direction === "right") {
        // The cells of this row (the last row may be short).
        const first = c.row * columns
        const last = Math.min(first + columns, count) - 1
        const next = index + (direction === "right" ? 1 : -1)
        if (next >= first && next <= last)
            return next
        return wrap ? (direction === "right" ? first : last) : index
    }
    // Up and down keep the column; a column shorter than the others (the
    // short last row) ends one row higher.
    const step = direction === "down" ? 1 : -1
    const below = at(c.row + step, c.column, count, columns)
    if (below >= 0)
        return below
    if (!wrap)
        return index
    if (step > 0)
        return c.column // the top of the column
    // The bottom of the column: the last row if it reaches this column.
    for (let r = lastRow; r >= 0; --r) {
        const i = at(r, c.column, count, columns)
        if (i >= 0)
            return i
    }
    return index
}

// The columns of the overview, which always is a grid: the user's, else
// as square as the count allows (4 → 2 × 2, 9 → 3 × 3, 5 → 3 × 2).
function overviewColumns(count, columns) {
    if (columns > 0)
        return columns
    return Math.max(1, Math.ceil(Math.sqrt(count)))
}
