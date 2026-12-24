# SPDX-License-Identifier: MPL-2.0
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.

# QML module UShellNT.Theme: the Theme tokens and the material components
# every widget draws with. Linked statically into the host.
qt_add_library(ushellnt_theme STATIC)
set_source_files_properties(BarTipState.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)
qt_add_qml_module(ushellnt_theme
    URI UShellNT.Theme
    VERSION 1.0
    OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/qml/UShellNT/Theme
    SOURCES
        theme.h theme.cpp
        accent.h accent.cpp
        kdecolors.h kdecolors.cpp
        pointerwatch.h pointerwatch.cpp
        icontheme.h icontheme.cpp
        fontfaces.h
    QML_FILES
        GlassSurface.qml
        Capsule.qml
        Popover.qml
        PopoverLink.qml
        Glow.qml
        TextHalo.qml
        ScrollHint.qml
        FocusInView.qml
        FocusRing.qml
        TouchHold.qml
        BarTip.qml
        BarTipState.qml
        IconWave.qml
        WidgetGlyph.qml
    RESOURCES
        colors/catppuccin-mocha.json
        colors/catppuccin-latte.json
        colors/nord.json
        colors/rose-pine.json
        colors/gruvbox-dark.json
        colors/tokyo-night.json
        colors/deckle.json
        colors/jig.json
        colors/tallow.json
)
target_link_libraries(ushellnt_theme PUBLIC Qt6::Core Qt6::Gui Qt6::Qml Qt6::Quick)
target_include_directories(ushellnt_theme PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
