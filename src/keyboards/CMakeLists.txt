# Custom layout data. Only reached when ENABLE_CUSTOM_LAYOUT is ON.
# File names are listed explicitly: a glob would also pick up the pending
# virtualkeyboardui-zh_CN.ext.json, which is not a valid Custom layout yet.
set(VIRTUALKEYBOARDUI_LAYOUT_JSON
    virtualkeyboardui-us.json
    virtualkeyboardui-ru.json
    virtualkeyboardui-ko.json
    virtualkeyboardui-zh_CN.json
    virtualkeyboardui-zh_TW.json
    virtualkeyboardui-ja.json
    virtualkeyboardui-us.ext.json
    virtualkeyboardui-ru.ext.json
    virtualkeyboardui-ko.ext.json)

# Same directory the selection code scans for relative Layout names
# (StandardPath PkgData + "virtualkeyboardui"). The value comes from
# Fcitx5Utils; DESTDIR still relocates it at install time.
install(FILES ${VIRTUALKEYBOARDUI_LAYOUT_JSON}
    DESTINATION "${FCITX_INSTALL_PKGDATADIR}/virtualkeyboardui")

# The example config and the specification notes live next to the data
# they describe. The addon reads exactly "layouts.conf", so the
# ".example" name can never be mistaken for an active configuration, and
# the docs are not ".json" so Layout name resolution ignores them too.
install(FILES layouts.conf.example README.md README.ja.md
    DESTINATION "${FCITX_INSTALL_PKGDATADIR}/virtualkeyboardui")
