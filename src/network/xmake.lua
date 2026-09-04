-- ============================================================
-- 网络请求子项目 (libcurl + libuv)
-- ============================================================
add_requires("libwebsockets", { configs = { libuv = true, ssl = false } })
add_requires("libcurl", { configs = { boringssl = true } })
if not has_config("node_dir") or get_config("node_dir") == "" then
    add_requires("libuv")
end

target("network", function () 
    set_kind("static")

    add_includedirs(
        path.join(os.scriptdir(), "."),
        path.join(os.scriptdir(), ".."),
        { public = true }
    )
    add_headerfiles("**.h", { public = true })
    add_files("**.cpp")

    add_defines(
        "CURL_STATICLIB",
        "CURL_STRICTER",
        { public = true }
    )

    add_deps(
        "base",
        { public = true }
    )

    add_packages(
        "libcurl",
        "libuv",
        "libwebsockets",
        { public = true }
    )

    -- 根据不同的后端添加链接库
    if is_plat("windows") then
        -- BoringSSL 后端需要的链接库
        add_syslinks(
            "crypt32",
            "ws2_32",
            "advapi32",
            "user32"
        )
    end
end)
