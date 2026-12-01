-- V8 层泄漏测试目标，由主工程根 xmake.lua 在 --leak_tests=y 时 include。
-- 必须从主工程构建，才能让 src/core_sdk 的 WebIDL 生成规则正确解析
-- os.projectdir()。
target("leak_v8", function ()
    set_kind("binary")
    add_files(
        path.join(os.scriptdir(), "src/leak_v8.cpp"),
        path.join(os.scriptdir(), "src/bench_mem.cpp")
    )
    add_deps("interface")
    add_syslinks("psapi", "dbghelp")
    if is_mode("debug") then
        set_values("windows.subsystem", "console")
    end
end)

-- Qt 日志控件（QPlainTextEdit::appendPlainText）的追加式增长演示。
target("leak_gui_log", function ()
    set_kind("binary")
    add_rules("qt.widgetapp_static")
    add_files(path.join(os.scriptdir(), "src/leak_gui_log.cpp"))
    add_syslinks("psapi")
    if is_mode("debug") then
        set_values("windows.subsystem", "console")
    end
end)
