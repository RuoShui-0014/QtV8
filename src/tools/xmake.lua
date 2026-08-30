rule("json-gen-cpp")
    set_extensions(".json", ".json5")

    on_config(function (target)
        import("core.base.json")

        local sourcefile_dir = path.join(target:autogendir(), "rules", "v8", "json")
        local script_dir = path.join(os.projectdir(), "src/tools/json_gen_cpp")
        local script_main = path.join(script_dir, "gen_cpp_binding.py")
        local script_deps = {
            script_main,
            path.join(script_dir, "code_template.py"),
            path.join(script_dir, "type_map.py"),
            path.join(script_dir, "utils.py")
        }

        local gen_mtime = 0
        for _, dep in ipairs(script_deps) do
            local mtime = os.mtime(dep)
            if mtime and mtime > gen_mtime then
                gen_mtime = mtime
            end
        end

        local root_dir = target:scriptdir()
        local json_files = {}
        for _, pattern in ipairs({ "**.json", "**.json5" }) do
            for _, file in ipairs(os.files(path.join(root_dir, pattern))) do
                table.insert(json_files, file)
            end
        end

        os.mkdir(sourcefile_dir)

        os.execv("python", { script_main, "--gen-info-file", "--root-dir", root_dir, "--output-dir", sourcefile_dir })

        -- interface_name_map.json 由 --gen-info-file 生成，包含跨文件的接口信息
        -- （暴露关系等）。任一 .json 变更都会使其重建（mtime 变新），因此某个
        -- json 的修改（如 event.json 的 LegacyNoInterfaceObject）会导致其他
        -- json 生成的源文件（如 v8_dao.cpp）也需要重新生成，避免编译缓存下
        -- dao.json 不重新生成的 bug。
        local info_file = path.join(sourcefile_dir, "interface_name_map.json")
        local info_mtime = os.mtime(info_file) or 0

        for _, json_file in ipairs(json_files) do
            local source_h = path.join(sourcefile_dir, "v8_" .. path.basename(json_file) .. ".h")
            local source_cpp = path.join(sourcefile_dir, "v8_" .. path.basename(json_file) .. ".cpp")
            local need_gen = false
            if not os.isfile(source_cpp) or not os.isfile(source_h) then
                need_gen = true
            else
                local json_mtime = os.mtime(json_file) or 0
                local source_mtime = os.mtime(source_cpp) or 0
                if json_mtime > source_mtime or gen_mtime > source_mtime
                   or info_mtime > source_mtime then
                    need_gen = true
                end
            end
            if need_gen then
                cprint("${color.build.object}generating.v8 %s", json_file)
                os.execv("python", { script_main, "--input", json_file, "--root-dir", root_dir, "--output-dir", sourcefile_dir })
            end
        end

        -- 添加头文件目录
        target:add("includedirs", sourcefile_dir, { public = true })
        -- 根据 interface_name_map.json 文件
        local interface_info = json.loadfile(path.join(sourcefile_dir, "interface_name_map.json"))
        for key, value in pairs(interface_info) do
            if value.type == "v8_interface" then
                local source_h = path.join(sourcefile_dir, "v8_" .. value.file_name .. ".h")
                if os.isfile(source_h) then
                    target:add("headerfiles", source_h)
                end
                local source_cpp = path.join(sourcefile_dir, "v8_" .. value.file_name .. ".cpp")
                if os.isfile(source_cpp) then
                    target:add("files", source_cpp)
                end
            elseif value.type == "v8_struct" then
                local source_h = path.join(sourcefile_dir, value.file_name .. ".h")
                if os.isfile(source_h) then
                    target:add("headerfiles", source_h)
                end
                local source_cpp = path.join(sourcefile_dir, value.file_name .. ".cpp")
                if os.isfile(source_cpp) then
                    target:add("files", source_cpp)
                end
            end
        end
    end)

    on_clean(function (target)
        local sourcefile_dir = path.join(target:autogendir(), "rules", "v8", "json")
        if os.isdir(sourcefile_dir) then
            os.rmdir(sourcefile_dir)
        end
    end)

    -- on_config(function (target)
    --     local sourcefile_dir = path.join(target:autogendir(), "rules", "v8", "json")
    --     if not os.isdir(sourcefile_dir) then
    --         os.mkdir(sourcefile_dir)
    --     end
    --     target:add("includedirs", path.absolute(sourcefile_dir, os.projectdir()), { public = true })
    --     local script_dir = path.join(os.projectdir(), "src/tools/json_gen_cpp")
    --     local script_main = path.join(script_dir, "gen_json_binding.py")
    --     os.execv("python", { script_main, "--gen-info-file", "--root-dir", target:scriptdir(), "--output-dir", sourcefile_dir })
    -- end)
    -- on_buildcmd_file(function (target, batchcmds, sourcefile_json, opt)
    --     import("core.base.json")
    --     local root_dir = target:scriptdir()
    --     local sourcefile_dir = path.join(target:autogendir(), "rules", "v8", "json")
    --     local script_main = path.join(os.scriptdir(), "json_gen_cpp/gen_json_binding.py")
    --     local jsonfile_h = path.join(sourcefile_dir, "v8_" .. path.basename(sourcefile_json) .. ".h")
    --     local jsonfile_cpp = path.join(sourcefile_dir, "v8_" .. path.basename(sourcefile_json) .. ".cpp")

    --     local objectfile = target:objectfile(jsonfile_cpp)
    --     table.insert(target:objectfiles(), objectfile)

    --     batchcmds:show_progress(opt.progress, "${color.build.object}compiling.v8.json %s", sourcefile_json)
    --     batchcmds:mkdir(sourcefile_dir)
    --     batchcmds:vrunv("python", { script_main, sourcefile_json, "--root-dir", root_dir, "--output-dir", sourcefile_dir })
    --     batchcmds:compile(jsonfile_cpp, objectfile)

    --     batchcmds:add_depfiles(sourcefile_json)
    --     local dependfile = target:dependfile(objectfile)
    --     batchcmds:set_depmtime(os.mtime(dependfile))
    --     batchcmds:set_depcache(target:dependfile(dependfile))

    --     local interface_info = json.loadfile(path.join(sourcefile_dir, "interface_name_map.json"))
    --     for _, struct_name in ipairs(interface_info[iface_name]["structs"]) do
    --         local struct_file_name = interface_info[struct_name]["file_name"]
    --         local structfile_h = path.join(sourcefile_dir, struct_file_name .. ".h")
    --         local structfile_cpp = path.join(sourcefile_dir, struct_file_name .. ".cpp")
    --         local structobjectfile = target:objectfile(structfile_cpp)
    --         table.insert(target:objectfiles(), structobjectfile)

    --         local dependfile = target:dependfile(structobjectfile)
    --         batchcmds:set_depmtime(os.mtime(dependfile))
    --         batchcmds:set_depcache(target:dependfile(dependfile))
    --     end
    -- end)
rule_end()

rule("idl-gen-cpp")
    set_extensions(".idl", ".webidl")

    on_config(function (target)
        import("core.base.json")

        local sourcefile_dir = path.join(target:autogendir(), "rules", "v8", "idl")
        local script_dir = path.join(os.projectdir(), "src/tools/idl_gen_cpp")
        local script_main = path.join(script_dir, "gen_cpp_binding.py")
        local script_deps = {
            script_main,
            path.join(script_dir, "code_template.py"),
            path.join(script_dir, "type_map.py"),
            path.join(script_dir, "utils.py")
        }

        local gen_mtime = 0
        for _, dep in ipairs(script_deps) do
            local mtime = os.mtime(dep)
            if mtime and mtime > gen_mtime then
                gen_mtime = mtime
            end
        end

        local root_dir = target:scriptdir()
        -- 生成代码所在的 C++ 命名空间：目标可通过
        -- set_values("idl_gen_namespace", "svm") 覆盖，缺省 dweb。
        local namespace = target:values("cpp_namespace") or "dweb"
        -- 收集 .idl 与 .webidl 两种 Web IDL 源文件。
        local idl_files = {}
        for _, pattern in ipairs({ "**.idl", "**.webidl" }) do
            for _, file in ipairs(os.files(path.join(root_dir, pattern))) do
                table.insert(idl_files, file)
            end
        end

        os.mkdir(sourcefile_dir)

        os.execv("python", { script_main, "--gen-info-file", "--root-dir", root_dir, "--output-dir", sourcefile_dir })

        -- interface_name_map.json 由 --gen-info-file 生成，包含跨文件的接口信息
        -- （暴露关系等）。任一 .idl 变更都会使其重建（mtime 变新），因此某个
        -- idl 的修改会导致其他 idl 生成的源文件也需要重新生成，避免编译缓存
        -- 下相关接口不重新生成的 bug。
        local info_file = path.join(sourcefile_dir, "interface_name_map.json")
        local info_mtime = os.mtime(info_file) or 0
        for _, json_file in ipairs(idl_files) do
            local source_h = path.join(sourcefile_dir, "v8_" .. path.basename(json_file) .. ".h")
            local source_cpp = path.join(sourcefile_dir, "v8_" .. path.basename(json_file) .. ".cpp")
            local need_gen = false
            if not os.isfile(source_cpp) or not os.isfile(source_h) then
                need_gen = true
            else
                local json_mtime = os.mtime(json_file) or 0
                local source_mtime = os.mtime(source_cpp) or 0
                if json_mtime > source_mtime or gen_mtime > source_mtime
                   or info_mtime > source_mtime then
                    need_gen = true
                end
            end
            if need_gen then
                cprint("${color.build.object}generating.v8 %s", json_file)
                os.execv("python", {
                    script_main,
                    "--input", json_file,
                    "--root-dir", root_dir,
                    "--output-dir", sourcefile_dir,
                    "--namespace", namespace
                })
            end
        end

        -- 添加头文件目录
        target:add("includedirs", sourcefile_dir, { public = true })
        -- 根据 interface_name_map.json 文件
        local interface_info = json.loadfile(path.join(sourcefile_dir, "interface_name_map.json"))
        for key, value in pairs(interface_info) do
            if value.type == "v8_interface" then
                local source_h = path.join(sourcefile_dir, "v8_" .. value.file_name .. ".h")
                if os.isfile(source_h) then
                    target:add("headerfiles", source_h)
                end
                local source_cpp = path.join(sourcefile_dir, "v8_" .. value.file_name .. ".cpp")
                if os.isfile(source_cpp) then
                    target:add("files", source_cpp)
                end
            elseif value.type == "v8_struct" then
                local source_h = path.join(sourcefile_dir, value.file_name .. ".h")
                if os.isfile(source_h) then
                    target:add("headerfiles", source_h)
                end
                local source_cpp = path.join(sourcefile_dir, value.file_name .. ".cpp")
                if os.isfile(source_cpp) then
                    target:add("files", source_cpp)
                end
            end
        end
    end)

    on_clean(function (target)
        local sourcefile_dir = path.join(target:autogendir(), "rules", "v8", "idl")
        if os.isdir(sourcefile_dir) then
            os.rmdir(sourcefile_dir)
        end
    end)
rule_end()