target("embedder", function ()
    set_kind("static")

    add_includedirs(
        path.join(os.scriptdir(), "."),
        path.join(os.scriptdir(), ".."),
        { public = true }
    )
    add_headerfiles("**.h")
    add_files("**.cpp")

    local v8_dir = get_config("v8_dir")
    if v8_dir and v8_dir ~= "" then
        add_includedirs(
            v8_dir,
            path.join(v8_dir, "include"),
            path.join(v8_dir, "include/libplatform"),
            { public = true }
        )
        add_linkdirs(path.join(v8_dir, "out/clang_x64_release/obj"))
        add_links("v8_monolith")
        if is_plat("windows") then
            add_syslinks("winmm", "dbghelp")
        end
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
        { public = true }
    )

    add_deps(
        "base",
        "network",
        "run_loop"
    )
end)