-- 独立的内存泄漏测试工程（不参与主工程构建）。
--
-- 只包含网络层（base + network）目标；V8 层测试因为需要 WebIDL 代码生成规则
-- （os.projectdir() 必须指向主工程根目录），由主工程的 --leak_tests=y 选项
-- 构建（见 bench/leak/targets.lua）。
--
-- 用法：
--   cd bench/leak
--   xmake f -P . -y -m release
--   xmake build -P . -y leak_net
set_xmakever("3.0.0")
set_project("QtV8LeakNet")
set_version("0.1.0")
set_languages("cxx23")

set_toolchains("clang-cl[vs=2022]")
set_runtimes("MT")

includes("../../config/xmake.lua")
add_repositories("local-repo ../..")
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

includes("../../src/base")
includes("../../src/network")
includes("../../src/run_loop")

-- 网络层压力 + 分配器统计。
target("leak_net", function ()
    set_kind("binary")
    add_files(
        "src/leak_net.cpp",
        "src/alloc_tracker.cpp",
        "src/bench_mem.cpp"
    )
    add_deps("network")
    add_syslinks("psapi", "dbghelp")
    if is_mode("debug") then
        set_values("windows.subsystem", "console")
    end
end)

-- run_loop 延时任务（定时器）注册表泄漏测试。
target("leak_runloop", function ()
    set_kind("binary")
    add_files(
        "src/leak_runloop.cpp",
        "src/alloc_tracker.cpp",
        "src/bench_mem.cpp"
    )
    add_deps("run_loop")
    add_syslinks("psapi", "dbghelp")
    if is_mode("debug") then
        set_values("windows.subsystem", "console")
    end
end)
