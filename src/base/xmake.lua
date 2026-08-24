add_requires("boost", { configs = { smart_ptr = true } })
add_requires("spdlog", { configs = { header_only = true } })
add_requires(
    "abseil",
    "simdutf"
)

target("base")
    set_kind("static")

    add_includedirs(
        path.join(os.scriptdir(), "."),
        path.join(os.scriptdir(), ".."),
        { public = true }
    )
    add_headerfiles("**.h", { public = true })
    add_files(
        "logger.cpp"
    )

    if is_host("windows") then 
        add_defines(
            "OS_WIN",
            { public = true }
        )
    end
    if is_mode("debug") then 
        add_defines(
            "SPDLOG_ACTIVE_LEVEL=SPDLOG_LEVEL_TRACE",
            { public = true }
        )
    end 
    add_defines(
        "NOMINMAX",
        { public = true }
    )
    
    add_packages(
        "abseil",
        "boost",
        "simdutf",
        "spdlog",
        { public = true }
    )
target_end()
