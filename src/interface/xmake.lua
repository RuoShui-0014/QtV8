target("interface", function ()
    set_kind("static")
    
    includes(path.join(os.projectdir(), "src/v8_embedded/rules.lua"))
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
        "**.webidl"
    )

    add_deps(
        "base",
        "network",
        "v8_embedded",
        { public = true }
    )
end)
