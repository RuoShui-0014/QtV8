-- 
add_requires("concurrentqueue")
add_requires(
    "libuv"
)

target("run_loop", function ()  
    set_kind("static")

    add_includedirs(
        path.join(os.scriptdir(), "."),
        path.join(os.scriptdir(), ".."),
        { public = true }
    )
    add_headerfiles(
        "**.h",
        { public = true }
    )
    add_files(
        "**.cpp"
    )

    add_deps(
        "dao::base",
        { public = true }
    )
    add_packages(
        "concurrentqueue",
        "libuv",
        { public = true }
    )
end)