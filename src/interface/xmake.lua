add_requires(
    "simdutf"
)

includes(path.join(os.projectdir(), "src/tools/xmake.lua"))

target("interface")
    set_kind("static")
    -- add_rules("json.cxx")
    add_rules("idl.cxx", { cxx_namespace = "qtv8" })

    add_includedirs(
        path.join(os.scriptdir(), "."),
        path.join(os.scriptdir(), ".."),
        { public = true }
    )

    add_headerfiles("**.h")
    add_files(
        "**.cpp"
    )
    add_files(
        -- "**.json"
        "**.webidl"
    )

    add_deps(
        "base",
        "embedder",
        { public = true }
    )
    add_packages(
        "simdutf",
        { public = true }
    )
target_end()
