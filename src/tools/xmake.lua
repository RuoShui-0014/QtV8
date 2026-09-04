rule("json.cxx", function () 
    set_extensions(".json", ".json5")

    on_prepare_files(function (target, jobgraph, sourcebatch, opt)
        if target:sourcebatches()["json.cxx"] == nil then
            return
        end

        local output_dir = path.join(target:autogendir(), "rules/v8/json")
        if not os.isdir(output_dir) then 
            os.mkdir(output_dir)
        end
        target:add("includedirs", output_dir, { public = true })

        local root_dir = target:scriptdir()
        local script_dir = path.join(os.scriptdir(), "json_gen_cpp")
        local script_main = path.join(script_dir, "gen_cpp_binding.py")
        local script_deps = {
            script_main,
            path.join(script_dir, "code_template.py"),
            path.join(script_dir, "type_map.py"),
            path.join(script_dir, "utils.py")
        }

        import("core.project.depend")
        import("utils.progress")

        local info_depend_file = path.join(output_dir, "json_build.d")
        local target_name = target:name()
        local job_name = "group-prepare-" .. target_name .. "/gen-info-file"
        jobgraph:add(job_name, function (index, total, opt) 
            depend.on_changed(function ()
                os.execv("python", {
                    script_main, "--gen-info-file",
                    "--root-dir", root_dir,
                    "--output-dir", output_dir
                })
            end, {
                dependfile = info_depend_file,
                files = script_deps
            })
        end, { groups = "group-prepare-" .. target_name })

        for _, sourcefile in ipairs(target:sourcebatches()["json.cxx"].sourcefiles) do
            local job_name = "group-gen-" .. target_name .. "/" .. path.basename(sourcefile)
            jobgraph:add(job_name, function (index, total, opt)
                local file = path.join(os.projectdir(), sourcefile)
                local json_depend_file = path.join(output_dir, "json_" .. path.basename(sourcefile) .. ".d")
                depend.on_changed(function ()
                    progress.show(opt.progress, "${color.build.object}gen json to cxx %s", sourcefile)
                    os.execv("python", {
                        script_main,
                        "--input", file,
                        "--root-dir", root_dir,
                        "--output-dir", output_dir
                    })
                end, {
                    dependfile = json_depend_file,
                    files = { file, info_depend_file }
                })
            end, { groups = "group-gen-" .. target_name })
        end

        local job_name = "group-add-" .. target_name .. "/source"
        jobgraph:add(job_name, function (index, total, opt) 
            import("core.base.json")
            local interface_info = json.loadfile(path.join(output_dir, "interface_name_map.json"))
            for key, value in pairs(interface_info) do
                if value.type == "v8_interface" then
                    local source_h = path.join(output_dir, "v8_" .. value.file_name .. ".h")
                    if os.isfile(source_h) then
                        target:add("headerfiles", source_h)
                    end
                    local source_cpp = path.join(output_dir, "v8_" .. value.file_name .. ".cpp")
                    if os.isfile(source_cpp) then
                        target:add("files", source_cpp)
                    end
                elseif value.type == "v8_struct" then
                    local source_h = path.join(output_dir, value.file_name .. ".h")
                    if os.isfile(source_h) then
                        target:add("headerfiles", source_h)
                    end
                    local source_cpp = path.join(output_dir, value.file_name .. ".cpp")
                    if os.isfile(source_cpp) then
                        target:add("files", source_cpp)
                    end
                end
            end
        end, { groups = "group-add-" .. target_name })

        jobgraph:add_orders(
            "group-prepare-" .. target_name,
            "group-gen-" .. target_name,
            "group-add-" .. target_name
        )
    end, { jobgraph = true })

    on_clean(function (target)
        local sourcefile_dir = path.join(target:autogendir(), "rules/v8/json")
        if os.isdir(sourcefile_dir) then
            os.rmdir(sourcefile_dir)
        end
    end)
end)

rule("webidl.cxx", function () 
    set_extensions(".webidl")

    on_prepare_files(function (target, jobgraph, sourcebatch, opt)
        if target:sourcebatches()["webidl.cxx"] == nil then
            return
        end

        local output_dir = path.join(target:autogendir(), "rules/v8/webidl")
        if not os.isdir(output_dir) then 
            os.mkdir(output_dir)
        end
        target:add("includedirs", output_dir, { public = true })

        local root_dir = target:scriptdir()
        local script_dir = path.join(os.scriptdir(), "idl_gen_cpp")
        local script_main = path.join(script_dir, "gen_cpp_binding.py")
        local script_deps = {
            script_main,
            path.join(script_dir, "code_template.py"),
            path.join(script_dir, "type_map.py"),
            path.join(script_dir, "utils.py")
        }

        import("core.project.depend")
        import("utils.progress")

        local info_depend_file = path.join(output_dir, "webidl_build.d")
        local target_name = target:name()
        local job_name = "group-prepare-" .. target_name .. "/gen-info-file"
        jobgraph:add(job_name, function (index, total, opt) 
            depend.on_changed(function ()
                os.execv("python", {
                    script_main, "--gen-info-file",
                    "--root-dir", root_dir,
                    "--output-dir", output_dir
                })
            end, {
                dependfile = info_depend_file,
                files = script_deps
            })
        end, { groups = "group-prepare-" .. target_name })

        local cxx_namespace = target:extraconf("rules", "webidl.cxx", "cxx_namespace")
        for _, sourcefile in ipairs(target:sourcebatches()["webidl.cxx"].sourcefiles) do
            local job_name = "group-gen-" .. target_name .. "/" .. path.basename(sourcefile)
            jobgraph:add(job_name, function (index, total, opt) 
                local file = path.join(os.projectdir(), sourcefile)
                local idl_depend_file = path.join(output_dir, "webidl_" .. path.basename(sourcefile) .. ".d")
                depend.on_changed(function ()
                    progress.show(opt.progress, "${color.build.object}gen webidl to cxx %s", sourcefile)
                    os.execv("python", {
                        script_main,
                        "--input", file,
                        "--root-dir", root_dir,
                        "--output-dir", output_dir,
                        "--namespace", cxx_namespace
                    })
                end, {
                    dependfile = idl_depend_file,
                    files = { file, info_depend_file },
                    values = { cxx_namespace }
                })
            end, { groups = "group-gen-" .. target_name })
        end

        local job_name = "group-add-" .. target_name .. "/source"
        jobgraph:add(job_name, function (index, total, opt)
            import("core.base.json")
            local interface_info = json.loadfile(path.join(output_dir, "interface_name_map.json"))
            for key, value in pairs(interface_info) do
                if value.type == "v8_interface" then
                    local source_h = path.join(output_dir, "v8_" .. value.file_name .. ".h")
                    if os.isfile(source_h) then
                        target:add("headerfiles", source_h)
                    end
                    local source_cpp = path.join(output_dir, "v8_" .. value.file_name .. ".cpp")
                    if os.isfile(source_cpp) then
                        target:add("files", source_cpp)
                    end
                elseif value.type == "v8_struct" then
                    local source_h = path.join(output_dir, value.file_name .. ".h")
                    if os.isfile(source_h) then
                        target:add("headerfiles", source_h)
                    end
                    local source_cpp = path.join(output_dir, value.file_name .. ".cpp")
                    if os.isfile(source_cpp) then
                        target:add("files", source_cpp)
                    end
                end
            end
        end, { groups = "group-add-" .. target_name })

        jobgraph:add_orders(
            "group-prepare-" .. target_name,
            "group-gen-" .. target_name,
            "group-add-" .. target_name
        )
    end, { jobgraph = true })

    on_clean(function (target)
        local output_dir = path.join(target:autogendir(), "rules/v8/webidl")
        if os.isdir(output_dir) then
            os.rmdir(output_dir)
        end
    end)
end)