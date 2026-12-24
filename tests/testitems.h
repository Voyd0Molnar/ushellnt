// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.
#pragma once

// Finding QML objects from a test, the same on every Qt the shell is built
// with (docs/testing.md, "Qt 6.8").
//
// On Qt 6.8.3 - the Windows build and the release - the delegates of a
// Repeater, ListView, GridView, Instantiator or Loader are child items of
// their parent item but not QObject children of what QObject::findChild
// starts from, so findChild("name") from a bar, a popover or a panel root
// misses a slot's tiles, a menu's rows or a list's buttons. Newer Qt (the
// Linux machine has 6.12) finds some of them, so a test that passes on Linux
// can fail on Windows. Everything here walks both trees: an object's QObject
// children, an item's child items, and a window's content item.

#include <QAnyStringView>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QScopedPointer>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSet>

#include <functional>
#include <memory>
#include <type_traits>

namespace TestItems {

// Every object under `root` (not `root` itself), nearest first, each once.
// `visit` returns true to stop.
inline void each(QObject *root, const std::function<bool(QObject *)> &visit)
{
    if (!root)
        return;
    QList<QObject *> queue;
    QSet<QObject *> seen{root};
    auto below = [&](QObject *o) {
        for (QObject *c : o->children())
            if (!seen.contains(c)) {
                seen.insert(c);
                queue.append(c);
            }
        if (auto *item = qobject_cast<QQuickItem *>(o)) {
            for (QQuickItem *c : item->childItems())
                if (!seen.contains(c)) {
                    seen.insert(c);
                    queue.append(c);
                }
        } else if (auto *window = qobject_cast<QQuickWindow *>(o)) {
            QQuickItem *content = window->contentItem();
            if (content && !seen.contains(content)) {
                seen.insert(content);
                queue.append(content);
            }
        } else if (o->metaObject()->indexOfProperty("contentItem") >= 0) {
            // A Popup (a popover, a menu): its content is an item of the
            // popup's own item, which need not be a QObject child of it.
            auto *content = o->property("contentItem").value<QQuickItem *>();
            if (content && !seen.contains(content)) {
                seen.insert(content);
                queue.append(content);
            }
        }
    };
    below(root);
    for (qsizetype i = 0; i < queue.size(); ++i) {
        QObject *o = queue.at(i);
        if (visit(o))
            return;
        below(o);
    }
}

namespace detail {
template<class T>
T cast(QObject *o)
{
    return qobject_cast<T>(o);
}
inline bool named(const QObject *o, QAnyStringView name)
{
    return name.isNull() || QAnyStringView::compare(o->objectName(), name) == 0;
}

// The root as a plain QObject *, whatever holds it: a pointer, a const
// pointer, std::unique_ptr (a window a test made), QScopedPointer, QPointer.
inline QObject *object(QObject *o) { return o; }
inline QObject *object(const QObject *o) { return const_cast<QObject *>(o); }
template<class P>
QObject *object(const std::unique_ptr<P> &p) { return p.get(); }
template<class P>
QObject *object(const QScopedPointer<P> &p) { return p.data(); }
template<class P>
QObject *object(const QPointer<P> &p) { return p.data(); }
} // namespace detail

// As root->findChild<T>(name), also through the item tree.
template<class T, class Root>
T findChild(const Root &root, QAnyStringView name = {})
{
    static_assert(std::is_pointer_v<T>, "TestItems::findChild<T *>");
    T found = nullptr;
    each(detail::object(root), [&](QObject *o) {
        if (T t = detail::cast<T>(o); t && detail::named(o, name))
            found = t;
        return found != nullptr;
    });
    return found;
}

// As root->findChildren<T>(name), also through the item tree.
template<class T, class Root>
QList<T> findChildren(const Root &root, QAnyStringView name = {})
{
    static_assert(std::is_pointer_v<T>, "TestItems::findChildren<T *>");
    QList<T> found;
    each(detail::object(root), [&](QObject *o) {
        if (T t = detail::cast<T>(o); t && detail::named(o, name))
            found.append(t);
        return false;
    });
    return found;
}

// The first item at or under `root`, by the item tree only, that `match`
// accepts (depth first, `root` itself included).
inline QQuickItem *findItem(QQuickItem *root, const std::function<bool(QQuickItem *)> &match)
{
    if (!root)
        return nullptr;
    if (match(root))
        return root;
    const QList<QQuickItem *> children = root->childItems();
    for (QQuickItem *c : children)
        if (QQuickItem *found = findItem(c, match))
            return found;
    return nullptr;
}

// The item called `name` at or under `root`, by the item tree.
inline QQuickItem *item(QQuickItem *root, const QString &name)
{
    return findItem(root, [&](QQuickItem *i) { return i->objectName() == name; });
}

} // namespace TestItems
