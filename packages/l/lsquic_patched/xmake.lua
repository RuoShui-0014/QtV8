-- 本地 lsquic 包覆盖：上游 xmake 包把 lsqpack 的 logger_ctx 传成 conn 指针，
-- 而独立构建的 ls-qpack 没有启用 LSQPACK_*_LOGGER_HEADER，会把 conn 当 FILE*
-- 调 fprintf，导致 QUIC 握手期间死锁。这里在编译前把 logger_ctx 置空。
package("lsquic_patched")
    set_homepage("https://github.com/litespeedtech/lsquic")
    set_description("LiteSpeed QUIC and HTTP/3 Library")
    set_license("MIT")

    add_urls("https://github.com/litespeedtech/lsquic/archive/refs/tags/$(version).tar.gz",
             "https://github.com/litespeedtech/lsquic.git")

    add_versions("v4.9.3", "3b947f7c798a4c3e16bdd9cb8d29f372a58d46a61fe4ab5b32f0f100c51d4644")
    add_patches(">=4.5.0", "patches/4.5.0/cmake.patch", "de37a5b5e13873a9af92fb69725e2dac60ca75354811e434cab52da50f8f694b")

    add_configs("fiu", {description = "Use Fault Injection in Userspace (FIU)", default = false, type = "boolean"})

    add_deps("cmake")
    add_deps("zlib", "ls-qpack", "ls-hpack")

    add_includedirs("include/lsquic")

    on_load(function (package)
        if not package:is_precompiled() and package:is_plat("windows") then
            package:add("deps", "strawberry-perl")
        end
        package:add("deps", "boringssl")
    end)

    on_install("!mingw and (!windows or windows|!arm64)", function (package)
        -- 关闭 lsqpack 的 logger_ctx（上游独立 ls-qpack 未启用 logger header，
        -- 会把 conn 指针当成 FILE*）。
        io.replace("src/liblsquic/lsquic_qenc_hdl.c",
            "lsqpack_enc_preinit(&qeh->qeh_encoder, (void *) conn);",
            "lsqpack_enc_preinit(&qeh->qeh_encoder, NULL);", {plain = true})
        io.replace("src/liblsquic/lsquic_qenc_hdl.c",
            "lsqpack_enc_init(&qeh->qeh_encoder, (void *) qeh->qeh_conn,",
            "lsqpack_enc_init(&qeh->qeh_encoder, NULL,", {plain = true})
        io.replace("src/liblsquic/lsquic_qdec_hdl.c",
            "lsqpack_dec_init(&qdh->qdh_decoder, (void *) conn,",
            "lsqpack_dec_init(&qdh->qdh_decoder, NULL,", {plain = true})

        -- 对齐 Edge/Chrome 实测的 QUIC transport parameters：
        -- 客户端 uni 流上限用 settings（默认代码用内部 esi 值）、
        -- active_connection_id_limit 不发送、datagram 帧上限 65536、
        -- version_information 发送 chosen=1 + [GREASE, 1]。
        io.replace("src/liblsquic/lsquic_enc_sess_ietf.c",
            "    params.tp_init_max_streams_uni\n                            = enc_sess->esi_max_streams_uni;",
            "    params.tp_init_max_streams_uni\n                            = settings->es_init_max_streams_uni;",
            {plain = true})
        io.replace("src/liblsquic/lsquic_enc_sess_ietf.c",
            "params.tp_active_connection_id_limit = MAX_IETF_CONN_DCIDS;",
            "params.tp_active_connection_id_limit = 2;", {plain = true})
        io.replace("src/liblsquic/lsquic_enc_sess_ietf.c",
            "                  |  (1 << TPI_ACTIVE_CONNECTION_ID_LIMIT)\n                  ;",
            "                  ;", {plain = true})
        io.replace("src/liblsquic/lsquic_enc_sess_ietf.c",
            "            params.tp_numerics[TPI_MAX_DATAGRAM_FRAME_SIZE]\n                                            = params.tp_max_udp_payload_size;",
            "            params.tp_numerics[TPI_MAX_DATAGRAM_FRAME_SIZE]\n                                            = 65536;",
            {plain = true})
        -- 让客户端始终发送 version_information：chosen=v1，第二个值为 GREASE。
        io.replace("src/liblsquic/lsquic_enc_sess_ietf.c",
            "    else if (enc_sess->esi_conn->cn_flags & LSCONN_VER_UPDATED)\n        set_tp_version_info(&params, settings->es_versions,\n                            enc_sess->esi_conn->cn_version);",
            "    else if (enc_sess->esi_conn->cn_flags & LSCONN_VER_UPDATED)\n        set_tp_version_info(&params, settings->es_versions,\n                            enc_sess->esi_conn->cn_version);\n    if (!(params.tp_set & (1 << TPI_VERSION_INFORMATION)))\n    {\n        params.tp_version_info[0] = LSQVER_I001;\n        params.tp_version_cnt = 1;\n        params.tp_set |= 1 << TPI_VERSION_INFORMATION;\n    }\n    if (params.tp_version_cnt == 1)\n        params.tp_version_info[params.tp_version_cnt++] = LSQVER_I001;\n    while (params.tp_version_cnt < 3)\n        params.tp_version_info[params.tp_version_cnt++] = LSQVER_I001;",
            {plain = true})
        io.replace("src/liblsquic/lsquic_trans_params.c",
            "#include <string.h>\n",
            "#include <string.h>\n#include <stdlib.h>\n", {plain = true})
        -- 允许客户端在本地 UDP 端口变化后更新当前 path 的 local address，
        -- 否则 lsquic 继续使用旧地址，迁移后的后续请求会卡住。
        io.replace("include/lsquic.h",
            "    LSQCP_ENABLE_BW_SAMPLER = 2,\n};",
            "    LSQCP_ENABLE_BW_SAMPLER = 2,\n    /** Update the current path's local sockaddr (struct sockaddr). */\n    LSQCP_LOCAL_ADDR = 3,\n};",
            {plain = true})
        io.replace("src/liblsquic/lsquic_full_conn_ietf.c",
            "    case LSQCP_ENABLE_BW_SAMPLER:\n        if (value_len != sizeof(int))\n            return -1;\n        memcpy(&enable_bw_sampler, value, sizeof(enable_bw_sampler));\n        lsquic_send_ctl_set_bw_sampler(&conn->ifc_send_ctl, enable_bw_sampler);\n        LSQ_INFO(\"bw sampler %s\",\n                 enable_bw_sampler ? \"enabled\" : \"disabled\");\n        return 0;",
            "    case LSQCP_ENABLE_BW_SAMPLER:\n        if (value_len != sizeof(int))\n            return -1;\n        memcpy(&enable_bw_sampler, value, sizeof(enable_bw_sampler));\n        lsquic_send_ctl_set_bw_sampler(&conn->ifc_send_ctl, enable_bw_sampler);\n        LSQ_INFO(\"bw sampler %s\",\n                 enable_bw_sampler ? \"enabled\" : \"disabled\");\n        return 0;\n    case LSQCP_LOCAL_ADDR:\n    {\n        if (value == NULL)\n            return -1;\n        const struct sockaddr *sa = (const struct sockaddr *) value;\n        size_t sa_len;\n        if (sa->sa_family == AF_INET)\n            sa_len = sizeof(struct sockaddr_in);\n        else if (sa->sa_family == AF_INET6)\n            sa_len = sizeof(struct sockaddr_in6);\n        else\n            return -1;\n        if (value_len < sa_len)\n            return -1;\n        memcpy(NP_LOCAL_SA(&CUR_CPATH(conn)->cop_path), sa, sa_len);\n        LSQ_INFO(\"local path address updated\");\n        return 0;\n    }",
            {plain = true})
        -- 客户端此前把服务端可发起的单向流硬编码为 3；HTTP/3 服务端在
        -- 我们通告 103 条后会创建第 4 条（如 priority/push）单向流，lsquic
        -- 会误判为超限并 CONNECTION_CLOSE。这里与 TP 的实际值保持一致。
        io.replace("src/liblsquic/lsquic_full_conn_ietf.c",
            "    if (flags & IFC_HTTP)\n        conn->ifc_max_streams_in[SD_UNI] = 3;\n    else\n        conn->ifc_max_streams_in[SD_UNI] = enpub->enp_settings.es_max_streams_in;",
            "    if (flags & IFC_HTTP)\n        conn->ifc_max_streams_in[SD_UNI] =\n            enpub->enp_settings.es_init_max_streams_uni;\n    else\n        conn->ifc_max_streams_in[SD_UNI] = enpub->enp_settings.es_max_streams_in;",
            {plain = true})
        -- 在客户端 SSL_new 后回调，让应用层可以对每个 SSL 应用 TLS 指纹
        -- （key_share/ALPS/ECH/扩展随机排列等只能逐 SSL 设置）。
        io.replace("src/liblsquic/lsquic_enc_sess_ietf.c",
            "#include \"lsquic_alarmset.h\"\n",
            "#include \"lsquic_alarmset.h\"\n\nvoid (*lsquic_ssl_configure_cb)(SSL *, void *) = NULL;\nvoid lsquic_set_ssl_configure_cb(void (*cb)(SSL *, void *))\n{\n    lsquic_ssl_configure_cb = cb;\n}\n",
            {plain = true})
        io.replace("src/liblsquic/lsquic_enc_sess_ietf.c",
            "    SSL_set_connect_state(enc_sess->esi_ssl);",
            "    if (lsquic_ssl_configure_cb)\n        lsquic_ssl_configure_cb(enc_sess->esi_ssl, peer_ctx);\n    SSL_set_connect_state(enc_sess->esi_ssl);",
            {plain = true})
        io.replace("src/liblsquic/lsquic_trans_params.c",
            "                for(i = 0; i < params->tp_version_cnt; ++i)\n                {\n                    tag = lsquic_ver2tag(params->tp_version_info[i]);\n                    WRITE_TO_P(&tag, 4);\n                }",
            "                for(i = 0; i < params->tp_version_cnt; ++i)\n                {\n                    if (!is_server && i == 1)\n                    {\n                        uint32_t grease = ((uint32_t)rand() & 0x0F0F0F0Fu) << 4\n                                        | 0x0A0A0A0Au;\n                        WRITE_TO_P(&grease, 4);\n                    }\n                    else\n                    {\n                        tag = lsquic_ver2tag(params->tp_version_info[i]);\n                        WRITE_TO_P(&tag, 4);\n                    }\n                }",
            {plain = true})

        local opt = {}
        opt.packagedeps = {"ls-qpack", "ls-hpack"}
        if package:is_plat("windows") then
            opt.cxflags = "-DWIN32"
            package:add("defines", "WIN32", "WIN32_LEAN_AND_MEAN")
        end
        io.replace("CMakeLists.txt", "-WX", "", {plain = true})

        local boringssl = package:dep("boringssl")
        io.replace("CMakeLists.txt",
            "lib${LIB_NAME}${LIB_SUFFIX}",
            "lib${LIB_NAME}" .. (boringssl:config("shared") and ".so" or ".a"), {plain = true})

        io.replace("src/liblsquic/CMakeLists.txt",
            "${SSLLIB_LIB_ssl} ${SSLLIB_LIB_crypto}",
            "${LIBSSL_LIB_ssl} ${LIBSSL_LIB_crypto}", {plain = true})

        local file = io.open("src/liblsquic/CMakeLists.txt", "a")
        file:print("set_target_properties(lsquic PROPERTIES LINKER_LANGUAGE CXX)")
        file:close()

        local configs = {
            "-DLSQUIC_BIN=OFF",
            "-DLSQUIC_TESTS=OFF",
            "-DBORINGSSL_DIR=" .. boringssl:installdir(),
            "-DBORINGSSL_LIB=" .. boringssl:installdir("lib"),
        }
        table.insert(configs, "-DCMAKE_BUILD_TYPE=" .. (package:is_debug() and "Debug" or "Release"))
        table.insert(configs, "-DLSQUIC_SHARED_LIB=" .. (package:config("shared") and "ON" or "OFF"))
        table.insert(configs, "-DLSQUIC_FIU=" .. (package:config("fiu") and "ON" or "OFF"))
        import("package.tools.cmake").install(package, configs, opt)
    end)

    on_test(function (package)
        assert(package:has_cfuncs("lsquic_global_init", {includes = "lsquic.h"}))
    end)
