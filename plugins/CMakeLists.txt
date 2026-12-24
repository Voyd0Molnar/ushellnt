# SPDX-License-Identifier: MPL-2.0
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.

# Official plugins with native code. QML-only plugins need no build.
file(GLOB _children LIST_DIRECTORIES true ${CMAKE_CURRENT_SOURCE_DIR}/*)
foreach(_child IN LISTS _children)
    if(EXISTS ${_child}/CMakeLists.txt)
        add_subdirectory(${_child})
        get_property(_targets DIRECTORY ${_child} PROPERTY BUILDSYSTEM_TARGETS)
        foreach(_target IN LISTS _targets)
            get_target_property(_type ${_target} TYPE)
            if(_type MATCHES "^(MODULE|SHARED)_LIBRARY$")
                list(APPEND _providers ${_target})
            endif()
        endforeach()
    endif()
endforeach()

# The providers' libraries go beside ushellnt-provider, where
# ServiceRegistry::libraryPath looks for an official plugin's library.
if(_providers)
    install(TARGETS ${_providers}
        RUNTIME DESTINATION ${USHELLNT_INSTALL_BINDIR}
        LIBRARY DESTINATION ${USHELLNT_INSTALL_BINDIR})
endif()
