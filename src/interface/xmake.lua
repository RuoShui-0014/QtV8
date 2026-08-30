add_requires(
    "abseil",
    "simdutf"
)

includes(path.join(os.projectdir(), "src/tools/xmake.lua"))

target("interface")
    set_kind("static")
    -- add_rules("json-gen-cpp")
    add_rules("idl-gen-cpp")
    set_values("cpp_namespace", "qtv8")

    add_includedirs(
        path.join(os.scriptdir(), "."),
        path.join(os.scriptdir(), ".."),
        { public = true }
    )

    add_headerfiles("**.h")
    add_files(
        "**.cpp"
    )
    -- add_files(
    --     "**.json"
    -- )
    add_files(
        "**.webidl"
    )

    add_deps(
        "base",
        "embedder",
        { public = true }
    )
    add_packages(
        "abseil",
        "simdutf",
        { public = true }
    )
target_end()
