add_library(noctalia_desktop_layout STATIC
    layoutengine.cpp
    layoutengine.h
)

target_link_libraries(noctalia_desktop_layout
    PUBLIC
        Qt6::Core
)

target_include_directories(noctalia_desktop_layout
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}
)

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(noctalia_desktop_layout PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_library(noctalia_desktop_theme_parser STATIC
    themeparser.cpp
)

target_link_libraries(noctalia_desktop_theme_parser
    PUBLIC
        Qt6::Core
        Qt6::Gui
)

target_include_directories(noctalia_desktop_theme_parser
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}
)

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(noctalia_desktop_theme_parser PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_library(noctalia_desktop_widget_parser STATIC
    widgetparser.cpp
)

target_link_libraries(noctalia_desktop_widget_parser
    PUBLIC
        Qt6::Core
)

target_include_directories(noctalia_desktop_widget_parser
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}
)

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(noctalia_desktop_widget_parser PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_library(noctalia_desktop_volume_classifier STATIC
    volumeclassifier.cpp
)

target_link_libraries(noctalia_desktop_volume_classifier
    PUBLIC
        Qt6::Core
)

target_include_directories(noctalia_desktop_volume_classifier
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}
)

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(noctalia_desktop_volume_classifier PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_library(noctalia_desktop_stack_engine STATIC
    stackclassifier.cpp
    stackmodel.h
)

target_link_libraries(noctalia_desktop_stack_engine
    PUBLIC
        Qt6::Core
)

target_include_directories(noctalia_desktop_stack_engine
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}
)

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(noctalia_desktop_stack_engine PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_library(noctalia_desktop_phase5_core STATIC
    phase5core.cpp
    phase5core.h
)

target_link_libraries(noctalia_desktop_phase5_core
    PUBLIC
        Qt6::Core
        Qt6::Gui
)

target_include_directories(noctalia_desktop_phase5_core
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}
)

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(noctalia_desktop_phase5_core PRIVATE -Wall -Wextra -Wpedantic)
endif()

set(NOCTALIA_DESKTOP_SRCS
    main.cpp
    application.cpp
    application.h
    settings.cpp
    settings.h
    xdgdir.cpp
    xdgdir.h
    launcher.cpp
    launcher.h
    surface.cpp
    surface.h
    shellbridge.cpp
    shellbridge.h
    thememanager.cpp
    thememanager.h
    widgettracker.cpp
    widgettracker.h
    volumesource.cpp
    volumesource.h
    managedshortcut.cpp
    managedshortcut.h
    screenassignments.cpp
    screenassignments.h
    stackproxymodel.cpp
    stackproxymodel.h
    desktopitemdelegate.cpp
    desktopitemdelegate.h
    quicklookdialog.cpp
    quicklookdialog.h
    desktopview.cpp
    desktopview.h
    desktopwindow.cpp
    desktopwindow.h
    desktoppreferencesdialog.cpp
    desktoppreferencesdialog.h
    desktopentrydialog.cpp
    desktopentrydialog.h
)

set(NOCTALIA_DESKTOP_UIS
    desktop-preferences.ui
    desktop-folder.ui
    desktopentrydialog.ui
)

qt6_add_dbus_adaptor(NOCTALIA_DESKTOP_DBUS_SRCS
    org.noctalia.Desktop.xml
    application.h
    NoctaliaDesktop::Application
    desktopadaptor
    DesktopAdaptor
)
set_source_files_properties(${NOCTALIA_DESKTOP_DBUS_SRCS} PROPERTIES SKIP_AUTOGEN ON)

add_executable(noctalia-desktop
    ${NOCTALIA_DESKTOP_SRCS}
    ${NOCTALIA_DESKTOP_DBUS_SRCS}
    ${NOCTALIA_DESKTOP_UIS}
)

target_compile_definitions(noctalia-desktop
    PRIVATE
        NOCTALIA_DESKTOP_VERSION="${PROJECT_VERSION}"
        NOCTALIA_DESKTOP_DATA_DIR="${CMAKE_INSTALL_FULL_DATADIR}/noctalia-desktop"
)

target_link_libraries(noctalia-desktop
    PRIVATE
        noctalia_desktop_layout
        noctalia_desktop_theme_parser
        noctalia_desktop_widget_parser
        noctalia_desktop_volume_classifier
        noctalia_desktop_stack_engine
        noctalia_desktop_phase5_core
        Qt6::Widgets
        Qt6::DBus
        LayerShellQtInterface
        fm-qt6
)

if(KF6WindowSystem_FOUND)
    target_compile_definitions(noctalia-desktop PRIVATE NOCTALIA_DESKTOP_HAS_KWINDOWSYSTEM=1)
    target_link_libraries(noctalia-desktop PRIVATE KF6::WindowSystem)
endif()

if(Qt6GuiPrivate_FOUND AND TARGET PkgConfig::WAYLAND_CLIENT)
    target_compile_definitions(noctalia-desktop PRIVATE NOCTALIA_DESKTOP_HAS_WAYLAND_INPUT_REGION=1)
    target_link_libraries(noctalia-desktop PRIVATE Qt6::GuiPrivate PkgConfig::WAYLAND_CLIENT)
    message(STATUS "Wayland wl_surface input-region passthrough: ENABLED")
else()
    message(STATUS "Wayland wl_surface input-region passthrough: DISABLED (Qt6GuiPrivate or wayland-client not found)")
endif()

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(noctalia-desktop PRIVATE -Wall -Wextra)
endif()

set(NOCTALIA_DESKTOP_TS_FILES
    ${CMAKE_CURRENT_SOURCE_DIR}/translations/noctalia-desktop_zh_CN.ts
)

if(Qt6LinguistTools_FOUND AND TARGET Qt6::lrelease)
    set(NOCTALIA_DESKTOP_QM_DIR "${CMAKE_CURRENT_BINARY_DIR}/translations")
    set(NOCTALIA_DESKTOP_QM_FILES "")
    foreach(ts_file IN LISTS NOCTALIA_DESKTOP_TS_FILES)
        get_filename_component(ts_name "${ts_file}" NAME_WE)
        set(qm_file "${NOCTALIA_DESKTOP_QM_DIR}/${ts_name}.qm")
        add_custom_command(
            OUTPUT "${qm_file}"
            COMMAND ${CMAKE_COMMAND} -E make_directory "${NOCTALIA_DESKTOP_QM_DIR}"
            COMMAND Qt6::lrelease "${ts_file}" -qm "${qm_file}"
            DEPENDS "${ts_file}"
            COMMENT "Compiling translation ${ts_name}.qm"
            VERBATIM
        )
        list(APPEND NOCTALIA_DESKTOP_QM_FILES "${qm_file}")
    endforeach()
    add_custom_target(noctalia_desktop_translations ALL
        DEPENDS ${NOCTALIA_DESKTOP_QM_FILES}
    )
    add_dependencies(noctalia-desktop noctalia_desktop_translations)
    install(FILES ${NOCTALIA_DESKTOP_QM_FILES}
        DESTINATION ${CMAKE_INSTALL_DATADIR}/noctalia-desktop/translations
    )
    message(STATUS "Qt translations: ENABLED (${NOCTALIA_DESKTOP_QM_DIR})")
else()
    message(STATUS "Qt translations: DISABLED (Qt6LinguistTools / lrelease not found)")
endif()

install(TARGETS noctalia-desktop
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)

install(FILES noctalia-desktop-pref.desktop
    DESTINATION ${CMAKE_INSTALL_DATADIR}/applications
)
