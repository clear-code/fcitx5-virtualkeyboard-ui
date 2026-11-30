if (INSTALL_THEME)
    add_subdirectory(themes)
endif()

set(VIRTUALKEYBOARDUI_WAYLAND_SRCS)
set(VIRTUALKEYBOARDUI_WAYLAND_LIBS)
if (WAYLAND_FOUND)
    set(VIRTUALKEYBOARDUI_WAYLAND_SRCS ${VIRTUALKEYBOARDUI_WAYLAND_SRCS}
        waylandui.cpp waylandwindow.cpp waylandeglwindow.cpp waylandshmwindow.cpp
        waylandpointer.cpp buffer.cpp waylandinputwindow.cpp)
    set(VIRTUALKEYBOARDUI_WAYLAND_LIBS ${VIRTUALKEYBOARDUI_WAYLAND_LIBS}
        Fcitx5::Module::Wayland Wayland::Client Fcitx5::Wayland::Core
        Fcitx5::Wayland::InputMethod)
else()
endif()

if (ENABLE_X11)
    set(VIRTUALKEYBOARDUI_WAYLAND_SRCS ${VIRTUALKEYBOARDUI_WAYLAND_SRCS}
        xcbui.cpp xcbwindow.cpp xcbtraywindow.cpp xcbinputwindow.cpp xcbmenu.cpp)
    set(VIRTUALKEYBOARDUI_WAYLAND_LIBS ${VIRTUALKEYBOARDUI_WAYLAND_LIBS} PkgConfig::CairoXCB Fcitx5::Module::XCB
        XCB::AUX XCB::ICCCM XCB::XINERAMA XCB::RANDR XCB::EWMH)
endif()

# The JSON keyboard layout loader is built as its own static library while the
# custom layout support is still not used by the virtual keyboard addon: no
# language keyboard nor CustomKeyboard creates a KeyboardLayout yet. Building it
# here keeps the loader compiled in every ENABLE_CUSTOM_LAYOUT configuration,
# including the ones with BUILD_TESTING=OFF, and gives the tests a single place
# to link it from. Link it into virtualkeyboardui once the keyboards start
# loading their layout files.
if (ENABLE_CUSTOM_LAYOUT)
    add_library(virtualkeyboardlayout STATIC virtualkeyboardlayout.cpp)
    target_include_directories(virtualkeyboardlayout PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_definitions(virtualkeyboardlayout PUBLIC USE_CUSTOM_LAYOUT=1)
    target_link_libraries(virtualkeyboardlayout
        Fcitx5::Core
        PkgConfig::Cairo PkgConfig::Pango
        PkgConfig::JsonC
        ${FMT_TARGET})
endif()

add_library(virtualkeyboardui MODULE
    classicui.cpp window.cpp theme.cpp inputwindow.cpp virtualkeyboard.cpp virtualkeygeneral.cpp
    virtualkeyboardi18n.cpp virtualkeyboardanthy.cpp virtualkeyboardpinyin.cpp virtualkeyboardrussian.cpp
    virtualkeyboardhangul.cpp virtualkeyboardchewing.cpp virtualkeyboardus.cpp ${VIRTUALKEYBOARDUI_WAYLAND_SRCS}
    )

if (CAIRO_EGL_FOUND)
set(CAIRO_EGL_LIBRARY PkgConfig::CairoEGL Wayland::Egl EGL::EGL)
else()
set(CAIRO_EGL_LIBRARY)
endif()

target_link_libraries(virtualkeyboardui
    Fcitx5::Core
    PkgConfig::Cairo PkgConfig::Pango
    PkgConfig::GdkPixbuf PkgConfig::GioUnix
    Fcitx5::Module::NotificationItem
    ${CAIRO_EGL_LIBRARY}
    ${VIRTUALKEYBOARDUI_WAYLAND_LIBS}
    ${FMT_TARGET})
if (ENABLE_X11)
    # In Fcitx 5.1.24 the public xcb_public.h includes xcb/xcb_ewmh.h and
    # declares the XCBModule "ewmh" addon function, which the XCB sources of
    # this module call, only when FCITX_XCB_EWMH is defined. Define it for
    # this target, same as the classicui bundled in Fcitx5 does. Fcitx 5.1.6
    # includes the header unconditionally and ignores this definition.
    target_compile_definitions(virtualkeyboardui PRIVATE FCITX_XCB_EWMH)
endif()
if (ENABLE_CUSTOM_LAYOUT)
    # Same definition as the loader library and the tests use, so that the
    # USE_CUSTOM_LAYOUT guarded parts of the headers describe the same classes
    # everywhere. Nothing in the addon refers to them yet.
    target_compile_definitions(virtualkeyboardui PRIVATE USE_CUSTOM_LAYOUT=1)
endif()
install(TARGETS virtualkeyboardui DESTINATION "${FCITX_INSTALL_ADDONDIR}")
configure_file(virtualkeyboardui.conf.in.in virtualkeyboardui.conf.in @ONLY)
fcitx5_translate_desktop_file(${CMAKE_CURRENT_BINARY_DIR}/virtualkeyboardui.conf.in virtualkeyboardui.conf)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/virtualkeyboardui.conf" DESTINATION "${FCITX_INSTALL_PKGDATADIR}/addon")

add_subdirectory(fcitx-wayland)
