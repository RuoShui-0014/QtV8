
target("embedder")
    set_kind("static")

    local function local_path(...)
        return path.join(os.scriptdir(), ...)
    end
    add_includedirs(
        local_path("."),
        local_path(".."),
        {public = true}
    )

    add_headerfiles("**.h")
    add_files("**.cpp")

    -- V8 engine
    local v8_src_dir = get_config("v8_src_dir")
    if v8_src_dir and v8_src_dir ~= "" then
        add_includedirs(
            v8_src_dir,
            path.join(v8_src_dir, "include"),
            path.join(v8_src_dir, "include/libplatform"),
            {public = true}
        )
        add_linkdirs(path.join(v8_src_dir, "out/clang_x64_release/obj"))
    end

    add_defines(
        "V8_COMPRESS_POINTERS",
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
        {public = true}
    )

    add_links("v8_monolith")
    if is_plat("windows") then
        add_syslinks("winmm", "dbghelp")
    end

    add_deps("base")
    add_packages("abseil")
target_end()