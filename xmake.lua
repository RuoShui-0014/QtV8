set_xmakever("3.0.0")
set_project("QtV8")
set_version("2.7.0")
set_languages("cxx23")

set_toolchains("clang-cl[vs=2022]")
set_runtimes("MT")

option("qt", function () 
    set_default("D:/Qt/6.9.1/msvc2022_x64_static_mt")
    set_showmenu(true)
    set_description("qt sdk directory path.")
end)

option("v8_dir", function () 
    set_default("E:/src/v8_14.6.202.34/v8")
    set_showmenu(true)
    set_description("v8 source directory path.")
end)

includes("config/xmake.lua")
-- 本地包仓库：packages/l/lsquic_patched（修复上游 lsquic 包 QPACK 日志死锁）。
add_repositories("local-repo .")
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
if is_mode("debug") then 
    add_rules(
        "plugin.compile_commands.autoupdate",
        { outputdir = ".vscode", lsp = "clangd" }
    )
end

includes("src")
includes("src/base")
includes("src/core_sdk")
includes("src/network")
includes("src/run_loop")
includes("src/v8_embedded")
