add_requires("libwebsockets", { configs = { libuv = true, ssl = false } })
-- 与 lsquic 依赖的 BoringSSL 保持同一份（否则 static link 会出现两套
-- BoringSSL 全局锁/初始化状态，QUIC 握手期间会死锁）。
add_requires("boringssl", { configs = { lto = false } })
add_requires(
    "brotli",
    "llhttp",
    "nghttp2",
    "zlib",
    "zstd",
    "lsquic_patched"
)
local node_sdk = get_config("node_sdk")
if node_sdk and os.isdir(node_sdk) then
    add_requires("libuv")
end

-- ===========================================================================
-- network_tls：BoringSSL 引擎（TLS 指纹 + 握手/加解密）
-- ===========================================================================
-- 单独成库的原因：Node SDK 的 include 目录里带了一套 OpenSSL 头，若与
-- BoringSSL 头同时可见会解析到 OpenSSL（没有 SSL_set1_group_ids /
-- GREASE 等 API）。这个目标不添加 Node 的 include，保证 <openssl/ssl.h>
-- 只解析到 BoringSSL。
target("network_tls", function ()
    set_kind("static")

    add_includedirs(
        path.join(os.scriptdir(), "."),
        path.join(os.scriptdir(), ".."),
        { public = true }
    )

    add_headerfiles("tls_engine.h", "tls_fingerprint.h", { public = true })
    add_files("tls_engine.cpp", "tls_fingerprint.cpp")

    add_deps("base", { public = true })
    add_packages("boringssl", { public = true })
    add_packages("brotli", "zlib", "zstd")

    if is_plat("windows") then
        add_syslinks("crypt32", "ws2_32", "advapi32")
    end
end)

-- ===========================================================================
-- network_h2：HTTP/2（nghttp2）
-- ===========================================================================
-- nghttp2 的 xmake 包在 Windows 上会加全局宏 ssize_t=int，而 libuv 的
-- uv/win.h 里有 typedef intptr_t ssize_t，同一 TU 会冲突。因此把
-- h2_connection.cpp 放进独立目标（不包含 uv.h），network 再依赖它。
target("network_h2", function ()
    set_kind("static")

    add_includedirs(
        path.join(os.scriptdir(), "."),
        path.join(os.scriptdir(), ".."),
        { public = true }
    )

    add_files("h2_connection.cpp")
    add_deps("base", { public = true })
    add_packages("nghttp2")
end)

target("network", function () 
    set_kind("static")

    add_includedirs(
        path.join(os.scriptdir(), "."),
        path.join(os.scriptdir(), ".."),
        { public = true }
    )

    add_headerfiles("**.h", { public = true })
    add_files("**.cpp|tls_engine.cpp|tls_fingerprint.cpp|h2_connection.cpp")

    local node_sdk = get_config("node_sdk")
    if node_sdk and os.isdir(node_sdk) then
        if is_plat("windows") then
            add_includedirs(
                path.join(get_config("node_sdk"), "include"),
                path.join(get_config("node_sdk"), "include/node")
            )
            add_linkdirs(path.join(get_config("node_sdk"), "win-x64"))
            add_links("node")
        elseif is_plat("linux") then
            add_includedirs(path.join(get_config("node_sdk"), "include/node"))
        end
    else
        add_packages(
            "libuv",
            { public = true }
        )
    end

    add_deps(
        "base",
        "network_tls",
        "network_h2",
        { public = true }
    )

    add_packages(
        "libwebsockets",
        "brotli",
        "llhttp",
        "zlib",
        "zstd",
        "lsquic_patched",
        { public = true }
    )

    if is_plat("windows") then
        add_syslinks(
            "crypt32",
            "ws2_32",
            "advapi32",
            "user32"
        )
    end
end)
