add_requires("abseil 20260107.0")
add_requires("spdlog", { configs = { header_only = true } })

-- mimalloc: V8 的 monolith（v8_dir 模式）自带 partition_alloc 的分配器 shim
-- （malloc/free/new/delete/_msize 等），再链接 mimalloc 的 override 会重复定义
-- （LNK2005）。因此只在 node_sdk 模式（V8 由 node.lib 提供）且显式开启
-- --enable_minimalloc 时使用 mimalloc；v8_dir 模式交给 V8 自带的 shim。
local function config_node_sdk()
    local node_sdk = get_config("node_sdk")
    if node_sdk and os.isdir(node_sdk) then
        return node_sdk
    end
    return nil
end

local use_minimalloc = get_config("enable_minimalloc") and config_node_sdk()
if use_minimalloc then
    add_requires("mimalloc", { configs = { override = true } })
end

target("dao-base", function ()
    set_kind("static")

    add_includedirs(
        path.join(os.scriptdir(), "."),
        path.join(os.scriptdir(), ".."),
        { public = true }
    )
    add_headerfiles("**.h")

    add_defines(
        "NOMINMAX",
        { public = true }
    )
    if is_mode("debug") then
        add_defines(
            "SPDLOG_ACTIVE_LEVEL=SPDLOG_LEVEL_TRACE",
            { public = true }
        )
    end

    add_packages(
        "abseil",
        "spdlog",
        { public = true }
    )

    if use_minimalloc then
        add_defines("ENABLE_MINIMALLOC", { public = true })
        add_packages("mimalloc", { public = true })
    end
end)

target("dao-base-module", function ()
    set_kind("static")

    add_includedirs(
        path.join(os.scriptdir(), "."),
        path.join(os.scriptdir(), ".."),
        { public = true }
    )
    add_headerfiles("**.h")
    add_files(
        "**.ixx",
        "**.cppm",
        { public = true }
    )

    add_packages("abseil", { public = true })
end)

target("dao-base-module-test", function ()
    set_kind("binary")

    add_files("test/main.cpp")
    add_deps("dao-base-module")
end)
