set_project("QtV8")
set_version("2.7.0")
set_languages("cxx20")

set_toolchains("clang-cl[vs=2022]")
set_runtimes("MT")

option("qt")
    set_default("D:/Qt/6.9.1/msvc2022_x64_static_mt")
    set_showmenu(true)
    set_description("qt directory path")
option_end()

option("v8_dir")
    set_default("E:/src/v8_13.0.245.18/v8")
    set_showmenu(true)
    set_description("v8 source directory path")
option_end()

includes("config/xmake.lua")
add_rules(
    "base.config",
    "mode.debug",
    "mode.release",
    {
        rtti = true,
        exceptions = true,
        unused_result = false
    }
)

includes("src/base")
includes("src/network")
includes("src/embedder")
includes("src/interface")
includes("src/run_loop")

target("QtV8")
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
        "src",
        "src/gui",
        "src/module"
    )
    add_files(
        "src/main.cpp",
        "src/gui/QtV8GUI.cpp",
        "src/gui/QtV8GUI.h",
        "src/gui/QtV8GUI.ui",
        "src/gui/themes.qrc",
        "src/gui/js_syntax_highlighter.cpp",
        "src/gui/js_syntax_highlighter.h",
        "src/gui/qt_v8_thread.cpp",
        "src/gui/qt_v8_thread.h",
        "src/gui/run_manager.cpp",
        "src/gui/run_manager.h",
        "src/gui/qt_console_delegate.cpp",
        "src/gui/qt_console_delegate.h",
        "src/module/qt_platform.cpp",
        "src/module/qt_platform.h",
        "src/module/initializer.cpp",
        "src/module/initializer.h",
        "src/module/isolate_handle.cpp",
        "src/module/isolate_handle.h",
        "src/module/context_handle.cpp",
        "src/module/context_handle.h"
    )

    add_deps(
        "embedder",
        "interface",
        "run_loop"
    )
target_end()

set_default("QtV8")