target("QtV8", function () 
    set_kind("binary")
    add_rules("qt.widgetapp_static")
    set_values("windows.subsystem", "console")
    -- if is_mode("release") then 
    --     set_policy("windows.manifest.uac", "admin")
    -- end 

    add_defines(
        "_ITERATOR_DEBUG_LEVEL=0"
    )

    add_includedirs(
        path.join(os.scriptdir(), "."),
        path.join(os.scriptdir(), ".."),
        "gui",
        "module",
        { public = true }
    )
    add_files(
        "main.cpp",
        "gui/QtV8GUI.cpp",
        "gui/QtV8GUI.h",
        "gui/QtV8GUI.ui",
        "gui/themes.qrc",
        "gui/js_syntax_highlighter.cpp",
        "gui/js_syntax_highlighter.h",
        "gui/qt_v8_thread.cpp",
        "gui/qt_v8_thread.h",
        "gui/run_manager.cpp",
        "gui/run_manager.h",
        "gui/qt_console_delegate.cpp",
        "gui/qt_console_delegate.h",
        "module/qt_platform.cpp",
        "module/qt_platform.h",
        "module/initializer.cpp",
        "module/initializer.h",
        "module/isolate_handle.cpp",
        "module/isolate_handle.h",
        "module/context_handle.cpp",
        "module/context_handle.h"
    )

    add_deps(
        "base",
        "embedder",
        "interface",
        "run_loop"
    )
end)

set_default("QtV8")