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

# Custom support is compiled even without tests, but is not selected by the
# addon yet. The static library depends only on public libraries, never MODULE.
if (ENABLE_CUSTOM_LAYOUT)
    add_library(virtualkeyboardlayout STATIC virtualkeyboardlayout.cpp virtualkeyboardcustom.cpp
        virtualkeyboardselection.cpp)
    set_target_properties(virtualkeyboardlayout PROPERTIES POSITION_INDEPENDENT_CODE ON)
    target_include_directories(virtualkeyboardlayout PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_definitions(virtualkeyboardlayout PUBLIC USE_CUSTOM_LAYOUT=1)
    target_link_libraries(virtualkeyboardlayout
        Fcitx5::Core
        PkgConfig::Cairo PkgConfig::Pango
        PkgConfig::JsonC
        ${FMT_TARGET})
    # Layout data, the example config and the notes are installed only
    # together with the custom layout support.
    add_subdirectory(keyboards)
endif()

add_library(virtualkeyboardui MODULE
    classicui.cpp window.cpp theme.cpp inputwindow.cpp virtualkeyboard.cpp virtualkeygeneral.cpp
    keyrepeat.cpp
    virtualkeyboardi18n.cpp virtualkeyboardanthy.cpp virtualkeyboardmozc.cpp virtualkeyboardpinyin.cpp virtualkeyboardrussian.cpp
    virtualkeyboardhangul.cpp virtualkeyboardchewing.cpp virtualkeyboardus.cpp ${VIRTUALKEYBOARDUI_WAYLAND_SRCS}
    )

include("${CMAKE_CURRENT_SOURCE_DIR}/../cmake/VirtualKeyboardUIExports.cmake")
virtualkeyboardui_limit_exports(virtualkeyboardui
    "${CMAKE_CURRENT_SOURCE_DIR}/virtualkeyboardui.exports.map")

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
    # PUBLIC USE_CUSTOM_LAYOUT and json-c usage requirements propagate from the
    # static library, consistently with the test executables.
    target_link_libraries(virtualkeyboardui virtualkeyboardlayout)
endif()
install(TARGETS virtualkeyboardui DESTINATION "${FCITX_INSTALL_ADDONDIR}")
configure_file(virtualkeyboardui.conf.in.in virtualkeyboardui.conf.in @ONLY)
fcitx5_translate_desktop_file(${CMAKE_CURRENT_BINARY_DIR}/virtualkeyboardui.conf.in virtualkeyboardui.conf)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/virtualkeyboardui.conf" DESTINATION "${FCITX_INSTALL_PKGDATADIR}/addon")

if (WAYLAND_FOUND)
    add_subdirectory(fcitx-wayland)
endif()
