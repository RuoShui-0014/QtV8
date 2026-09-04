add_requires(
    "simdutf"
)

target("interface", function ()
    set_kind("static")
    
    includes(path.join(os.projectdir(), "src/tools/xmake.lua"))
    -- add_rules("json.cxx")
    add_rules(
        "webidl.cxx",
        {
            private = true,
            cxx_namespace = "qtv8"
        }
    )

    add_includedirs(
        path.join(os.scriptdir(), "."),
        path.join(os.scriptdir(), ".."),
        { public = true }
    )

    add_headerfiles("**.h")
    add_files(
        "**.cpp",
        -- "**.json",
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
end)
