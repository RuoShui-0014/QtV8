add_requires("abseil 20260107.0")
add_requires("spdlog", { configs = { header_only = true } })
add_requires("mimalloc", { configs = { override = true } })

target("base", function ()
    set_kind("static")

    add_includedirs(
        path.join(os.scriptdir(), "."),
        path.join(os.scriptdir(), ".."),
        path.join(os.scriptdir(), "../.."),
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

    add_defines("ENABLE_MINIMALLOC", { public = true })
    add_packages("mimalloc", { public = true })
end)

target("base.module", function ()
    set_kind("static")

    add_includedirs(
        path.join(os.scriptdir(), "."),
        path.join(os.scriptdir(), ".."),
        path.join(os.scriptdir(), "../.."),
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

target("base.module.test", function ()
    set_kind("binary")

    add_files("test/module.cppm")
    add_deps("base.module")
end)
