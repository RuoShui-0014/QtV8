-- 独立网络基准工程：本地 HTTP/1.1 服务器 + 三种客户端（NetworkService / libcurl / cpp-httplib）
-- 用法：
--   cd bench/network
--   xmake f -y -m release
--   xmake build -y bench_server bench_net bench_curl bench_httplib
set_xmakever("3.0.0")
set_project("NetworkBench")
set_version("0.1.0")
set_languages("cxx23")
set_toolchains("clang-cl[vs=2022]")
set_runtimes("MT")

add_rules("mode.release", "mode.debug")
add_cxflags("/EHsc", "/Zc:__cplusplus", "/utf-8", { tools = { "clang_cl", "cl" } })

-- 复用主工程的本地包仓库（lsquic_patched）。
add_repositories("local-repo ../..")
-- 复用主工程的 base / network 目标定义（含全部依赖包）。
includes("../../src/base")
includes("../../src/network")

add_requires("libuv")
add_requires("libcurl")
add_requires("cpp-httplib")

-- 本地 HTTP/1.1 服务器（libuv），固定响应体，keep-alive。
target("bench_server", function ()
    set_kind("binary")
    add_files("src/bench_server.cpp")
    add_packages("libuv")
    add_syslinks("ws2_32")
end)

-- 本项目的 NetworkService 客户端。
target("bench_net", function ()
    set_kind("binary")
    add_files("src/bench_net.cpp")
    add_deps("network")
end)

-- 指纹一致性：离线导出 ClientHello / h2 帧，解析真实浏览器抓包。
target("fingerprint_test", function ()
    set_kind("binary")
    add_files("src/fingerprint_test.cpp")
    add_deps("network")
    add_packages("nghttp2")
end)

-- MASQUE CONNECT-UDP 握手探针。
target("masque_test", function ()
    set_kind("binary")
    add_files("src/masque_test.cpp")
    add_deps("network")
end)

-- libcurl 客户端。
target("bench_curl", function ()
    set_kind("binary")
    add_files("src/bench_curl.cpp")
    add_packages("libcurl")
end)

-- cpp-httplib 客户端。
target("bench_httplib", function ()
    set_kind("binary")
    add_files("src/bench_httplib.cpp")
    add_packages("cpp-httplib")
end)
