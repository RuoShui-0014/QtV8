rule("json.cxx", function () 
    set_extensions(".json", ".json5")

    on_prepare_files(function (target, jobgraph, sourcebatch, opt)
        import("utils.progress")
        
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

        local current_states = {}
        local last_states = {}
        local state_file = path.join(target:dependir(), "webidl/build_script.dat")
        if os.isfile(state_file) then 
            last_states = io.load(state_file)
        end 

        local script_changed = false
        for _, file in ipairs(script_deps) do
            local fullpath = path.join(os.projectdir(), file)
            local current_mtime = os.mtime(fullpath)
            current_states[file] = current_mtime
            if last_states[file] ~= current_mtime then
                script_changed = true
            end
        end
        for _, file in ipairs(sourcebatch.sourcefiles) do
            local fullpath = path.join(os.projectdir(), file)
            local current_mtime = os.mtime(fullpath)
            current_states[file] = current_mtime
            if last_states[file] ~= current_mtime then
                script_changed = true
            end
        end

        local info_depend_file = path.join(target:dependir(), "json/build_script.py.d")
        local target_name = target:name()
        local job_name = "group-prepare-" .. target_name .. "/gen-info-file"
        jobgraph:add(job_name, function (index, total, opt) 
            if script_changed then
                os.execv("python", {
                    script_main, "--gen-info-file",
                    "--root-dir", root_dir,
                    "--output-dir", output_dir
                })
            end
        end, { groups = "group-prepare-" .. target_name })

        for _, sourcefile in ipairs(sourcebatch.sourcefiles) do
            local job_name = "group-gen-" .. target_name .. "/" .. path.basename(sourcefile)
            jobgraph:add(job_name, function (index, total, opt)
                local fullpath = path.join(os.projectdir(), sourcefile)
                local current_mtime = os.mtime(fullpath)
                if last_states[sourcefile] ~= current_mtime then
                    progress.show(opt.progress or 0, "${color.build.object}generating.json to cxx %s", sourcefile)
                    os.execv("python", {
                        script_main,
                        "--input", file,
                        "--root-dir", root_dir,
                        "--output-dir", output_dir
                    })
                end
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
            io.save(state_file, current_states)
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
        import("utils.progress")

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

        local current_states = {}
        local last_states = {}
        local state_file = path.join(target:dependir(), "webidl/build_script.dat")
        if os.isfile(state_file) then 
            last_states = io.load(state_file)
        end 

        local script_changed = false
        for _, file in ipairs(script_deps) do
            local fullpath = path.join(os.projectdir(), file)
            local current_mtime = os.mtime(fullpath)
            current_states[file] = current_mtime
            if last_states[file] ~= current_mtime then
                script_changed = true
            end
        end
        for _, file in ipairs(sourcebatch.sourcefiles) do
            local fullpath = path.join(os.projectdir(), file)
            local current_mtime = os.mtime(fullpath)
            current_states[file] = current_mtime
            if last_states[file] ~= current_mtime then
                script_changed = true
            end
        end

        local info_depend_file = path.join(target:dependir(), "webidl/build_script.py.d")
        local target_name = target:name()
        local job_name = "group-prepare-" .. target_name .. "/gen-info-file"
        jobgraph:add(job_name, function (index, total, opt) 
            if script_changed then
                os.execv("python", {
                    script_main, "--gen-info-file",
                    "--root-dir", root_dir,
                    "--output-dir", output_dir
                })
            end
        end, { groups = "group-prepare-" .. target_name })

        local cxx_namespace = target:extraconf("rules", "webidl.cxx", "cxx_namespace")
        for _, sourcefile in ipairs(sourcebatch.sourcefiles) do
            local job_name = "group-gen-" .. target_name .. "/" .. path.basename(sourcefile)
            jobgraph:add(job_name, function (index, total, opt) 
                local fullpath = path.join(os.projectdir(), sourcefile)
                local current_mtime = os.mtime(fullpath)
                if last_states[sourcefile] ~= current_mtime then
                    progress.show(opt.progress or 0, "${color.build.object}generating.webidl to cxx %s", sourcefile)
                    os.execv("python", {
                        script_main,
                        "--input", fullpath,
                        "--root-dir", root_dir,
                        "--output-dir", output_dir,
                        "--namespace", cxx_namespace
                    })
                end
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
            io.save(state_file, current_states)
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