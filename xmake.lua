-- xmake.lua for QtV8
-- Build QtV8 using xmake (https://xmake.io)
-- Aligned with CMakeLists.txt configuration
--
-- Prerequisites: LLVM/Clang (clang-cl + lld-link) in PATH
--   e.g. set PATH=C:\Program Files\LLVM\bin;%PATH%
--
-- NOTE: clang-cl is REQUIRED — V8 lib is compiled with clang-cl,
-- MSVC link.exe cannot resolve cppgc symbols.
-- The hardcoded MSVC/WinKits lib paths are needed because xmake's
-- clang-cl toolchain does not auto-propagate them on clean rebuilds.
--
-- Usage:
--   $env:Path = "C:\Program Files\LLVM\bin;" + $env:Path
--   xmake f -m release
--   xmake -r

set_xmakever("2.7.0")
set_project("QtV8")
set_languages("cxx20")
set_policy("check.auto_ignore_flags", false)
set_config("pkg_installdir", "$(projectdir)/vendor")

-- ============================================================
-- Path configuration (match CMake variables)
-- Override via: xmake f --qt_dir=... --v8_src_dir=...
-- ============================================================
-- —— 选项 ——
option("v8_src_dir")
    set_default("E:/src/v8_13.0.245.18/v8")
    set_showmenu(true)
    set_description("V8 source directory path")
option_end()

-- —— 选项 ——
option("qt_dir")
    set_default("D:/Qt/6.9.1/msvc2022_x64_static_mt")
    set_showmenu(true)
    set_description("qt directory path")
option_end()

local qt_dir = "D:/Qt/6.9.1/msvc2022_x64_static_mt"
if qt_dir and qt_dir ~= "" then
    set_config("qt", qt_dir, {version = "6.9.1"})
end

-- Use clang-cl (REQUIRED: V8 lib compiled with clang-cl, MSVC link.exe incompatible)
set_toolchains("clang-cl[vs=2022]")
if is_plat("windows") then
    set_runtimes("MT")
end
add_rules("mode.debug", "mode.release")
if is_mode("debug") then 
    add_rules("plugin.compile_commands.autoupdate", {outputdir = ".vscode"})
end

add_cxflags("/utf-8", "/GR-", "-Wno-unused-result", {force = true})

-- ============================================================
-- Third-party dependencies (xmake package manager)
-- ============================================================
add_requires("abseil", {configs = {runtimes = "MT"}})

includes("src/base")
includes("src/embedder")
includes("src/interface")
-- ============================================================
-- Target: QtV8
-- ============================================================
target("QtV8")
    -- Enable Qt auto-processing (moc/uic/rcc) for Qt6 Widgets app
    add_rules("qt.widgetapp_static")
    if is_mode("release") then 
        set_policy("windows.manifest.uac", "admin")
    end 

    
    add_includedirs("./", "./src")
    add_files(
        "src/main.cpp",

        -- gui
        "src/gui/QtV8GUI.cpp",
        "src/gui/QtV8GUI.h",
        "src/gui/QtV8GUI.ui",
        "src/gui/qt_v8_thread.cpp",
        "src/gui/qt_v8_thread.h",
        "src/gui/v8_runner.cpp",
        "src/gui/v8_runner.h",
        "src/gui/qt_console_delegate.cpp",
        "src/gui/qt_console_delegate.h",

        -- base
        "src/base/logger.cpp",

        -- module
        "src/module/qt_platform.cpp",
        "src/module/qt_platform.h",
        "src/module/qt_task_runner.cpp",
        "src/module/qt_task_runner.h",
        "src/module/initializer.cpp",
        "src/module/initializer.h",
        "src/module/isolate_handle.cpp",
        "src/module/isolate_handle.h",
        "src/module/context_handle.cpp",
        "src/module/context_handle.h",
        "src/module/inspector/inspector_agent.cpp",
        "src/module/inspector/inspector_agent.h",

        -- embedder
        "src/embedder/v8_object_constructor.cpp",
        "src/embedder/v8_object_constructor.h",
        "src/embedder/generated_code_helper.cpp",
        "src/embedder/generated_code_helper.h",
        "src/embedder/wrapper_type_info.cpp",
        "src/embedder/wrapper_type_info.h",
        "src/embedder/script_wrappable.cpp",
        "src/embedder/script_wrappable.h",
        "src/embedder/v8_per_isolate_data.cpp",
        "src/embedder/v8_per_isolate_data.h",
        "src/embedder/v8_per_context_data.cpp",
        "src/embedder/v8_per_context_data.h",
        "src/embedder/v8_initialize.cpp",
        "src/embedder/v8_initialize.h",
        "src/embedder/copy_js_value.cpp",
        "src/embedder/copy_js_value.h",

        -- interface
        "src/interface/dao.cpp",
        "src/interface/dao.h",
        "src/interface/driver_loader.cpp",
        "src/interface/driver_loader.h",
        "src/interface/event.cpp",
        "src/interface/event.h"
    )

    add_defines(
        "NOMINMAX",
        "_ITERATOR_DEBUG_LEVEL=0"
    )

    -- Platform-specific defines
    if is_plat("windows") then
        add_defines("OS_WIN", "NOMINMAX", "_WIN32_WINNT=0x0601")
    elseif is_plat("linux") then
        add_defines("OS_LINUX")
    elseif is_plat("macosx") then
        add_defines("OS_MAC")
    end

    -- Debug define
    if is_mode("debug") then
        add_defines("DEBUG")
    end

    -- ============================================================
    -- Compiler flags (match CMake target_compile_options)
    -- ============================================================
    if is_plat("windows") then
        add_cxflags("/GR", "/EHsc", "/utf-8", { tools = { "clang_cl", "cl" } })
        add_cxflags("/wd4275", "/wd4251", "/wd4834", { tools = { "clang_cl", "cl" } })
        add_cxflags("-Wno-unused-result", { tools = { "clang_cl", "cl" } })
        if is_mode("debug") then
            add_cxflags("/Zi", { tools = { "clang_cl", "cl" } })
        elseif is_mode("release") then
            add_cxflags("/O2", { tools = { "clang_cl", "cl" } })
        end
    else
        -- GCC / Clang on Linux/macOS
        add_cxflags("-fno-rtti", "-fno-exceptions", "-Wno-unused-result")

        if is_mode("debug") then
            add_cxflags("-g")
        elseif is_mode("release") then
            add_cxflags("-O2")
        end
    end

    -- Windows system libs (only non-default deps; MSVC defaults auto-resolved)
    if is_plat("windows") then
        add_syslinks(
            "Secur32", "Winhttp", "ws2_32"
        )
    end

    -- Qt6 libraries (Core, Gui, Widgets auto-linked by qt.widgetapp_static) 
    -- WebSockets + Network must be linked manually
    add_links("Qt6WebSockets", "Qt6Network")

    -- Additional Qt module include/lib dirs (WebSockets/Network not auto-covered)
    if qt_dir and qt_dir ~= "" then
        add_linkdirs(path.join(qt_dir, "lib"))
        add_linkdirs(path.join(qt_dir, "plugins/platforms"))
        add_includedirs(path.join(qt_dir, "include/QtWebSockets"))
        add_includedirs(path.join(qt_dir, "include/QtWebSockets/6.9.1"))
        add_includedirs(path.join(qt_dir, "include/QtWebSockets/6.9.1/QtWebSockets"))
        add_includedirs(path.join(qt_dir, "include/QtNetwork"))
        add_includedirs(path.join(qt_dir, "include/QtNetwork/6.9.1"))
        add_includedirs(path.join(qt_dir, "include/QtNetwork/6.9.1/QtNetwork"))
    end

    add_packages("abseil")

    add_deps("embedder", "interface")
target_end()
