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


-- ============================================================
-- Path configuration (match CMake variables)
-- Override via: xmake f --qt_dir=... --v8_src_dir=...
-- ============================================================
local qt_dir = get_config("qt_dir") or "D:/Qt/6.9.1/msvc2022_x64_static_mt"
local v8_src_dir = get_config("v8_src_dir") or "E:/src/v8_13.0.245.18/v8"

-- Tell xmake Qt rules where to find the SDK (must be at root scope)
if qt_dir and qt_dir ~= "" then
    set_config("qt", qt_dir, {version = "6.9.1"})
end


-- Use clang-cl (REQUIRED: V8 lib compiled with clang-cl, MSVC link.exe incompatible)
set_toolchains("clang-cl[vs=2022]")
set_runtimes("MT")
add_rules("mode.debug", "mode.release")
if is_mode("debug") then 
    add_rules("plugin.compile_commands.autoupdate", {outputdir = ".vscode"})
end

-- ============================================================
-- Third-party dependencies (xmake package manager)
-- ============================================================
add_requires("abseil", {configs = {runtimes = "MT"}})

-- ============================================================
-- Target: QtV8
-- ============================================================
target("QtV8")
    -- Enable Qt auto-processing (moc/uic/rcc) for Qt6 Widgets app
    add_rules("qt.widgetapp_static")
    if is_mode("debug") then 
        set_policy("windows.manifest.uac", "admin")
    end 
    -- add_deps("v8_codegen")

    -- ============================================================
    -- Target: v8_codegen — generates V8 bridge C++ from JSON IDL files
    -- ============================================================
    on_config(function (target, opt)
        import("core.base.task")
        import("core.project.config")
        local gen_dir = path.join(config.builddir(), "generated", "interface")
        -- Run codegen now so target:add("files", ...) can find the sources
        os.exec("python tools/codegen/gen_all.py --output-dir " .. gen_dir)
        target:add("includedirs", gen_dir)
        target:add("files",
            path.join(gen_dir, "v8_dao.cpp"),
            path.join(gen_dir, "v8_dao.h"),
            path.join(gen_dir, "v8_event.cpp"),
            path.join(gen_dir, "v8_event.h"),
            path.join(gen_dir, "v8_driver_loader.cpp"),
            path.join(gen_dir, "v8_driver_loader.h")
        )
    end)

    -- ============================================================
    -- Source files (exact match with CMakeLists.txt add_executable)
    -- ============================================================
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

    -- ============================================================
    -- Compiler definitions (match CMake target_compile_definitions)
    -- ============================================================
    add_defines(
        -- V8 core defines (match v8_features.json + args.gn)
        -- "V8_ENABLE_SANDBOX",
        "V8_COMPRESS_POINTERS",
        -- "V8_COMPRESS_POINTERS_IN_SHARED_CAGE",
        "V8_TYPED_ARRAY_MAX_SIZE_IN_HEAP=64",
        "V8_INTL_SUPPORT",
        "V8_ATOMIC_OBJECT_FIELD_WRITES",
        "V8_ENABLE_LAZY_SOURCE_POSITIONS",
        "V8_SHARED_RO_HEAP",
        "V8_ENABLE_WEBASSEMBLY",
        -- Oilpan / cppgc defines
        "CPPGC_CAGED_HEAP",
        "CPPGC_YOUNG_GENERATION",
        "CPPGC_POINTER_COMPRESSION",
        "CPPGC_SLIM_WRITE_BARRIER",
        "CPPGC_ENABLE_LARGER_CAGE",
        -- General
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
    -- Include directories (match CMake target_include_directories)
    -- ============================================================
    -- Project root & src
    add_includedirs(".")
    add_includedirs("src")

    -- V8 engine
    if v8_src_dir and v8_src_dir ~= "" then
        add_includedirs(v8_src_dir)
        add_includedirs(path.join(v8_src_dir, "include"))
        add_includedirs(path.join(v8_src_dir, "include/libplatform"))
        add_linkdirs(path.join(v8_src_dir, "out/clang_x64_release/obj"))
    end

    -- ============================================================
    -- Compiler flags (match CMake target_compile_options)
    -- ============================================================
    if is_plat("windows") then
        add_cxflags("/GR", "/EHsc", "/utf-8", {tool = {"clang-cl", "cl"}})
        add_cxflags("/wd4275", "/wd4251", "/wd4834", {tool = {"clang-cl", "cl"}})
        add_cxflags("-Wno-unused-result", {tool = {"clang-cl"}})
        if is_mode("debug") then
            add_cxflags("/Zi", {tool = {"clang-cl", "cl"}})
        elseif is_mode("release") then
            add_cxflags("/O2", {tool = {"clang-cl", "cl"}})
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

    -- ============================================================
    -- Link libraries (match CMake target_link_libraries)
    -- ============================================================
    add_links("v8_monolith")
    -- Windows system libs (only non-default deps; MSVC defaults auto-resolved)
    if is_plat("windows") then
        add_syslinks(
            "winmm", "dbghelp",
            -- Qt6Network deps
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

    -- abseil-cpp (match CMake absl::flat_hash_map absl::node_hash_map)
    add_packages("abseil")

    -- ============================================================
    -- Output
    -- ============================================================
    set_targetdir("$(builddir)/$(mode)")

target_end()
