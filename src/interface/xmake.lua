-- 定义代码生成规则
rule("gen_v8_bindings")
    set_extensions(".json")

    on_build_file(function (target, sourcefile, opt)
        import("core.project.config")
        import("core.project.depend")

        local gen_dir = path.join(config.builddir(), "gen", "interface")
        target:add("includedirs", gen_dir, { public = true, generated = true })
        local script_1 = path.join(os.projectdir(), "src/interface/tools/code_gen/gen_interface.py")
        local script_2 = path.join(os.projectdir(), "src/interface/tools/code_gen/code_template.py")
        local script_3 = path.join(os.projectdir(), "src/interface/tools/code_gen/type_map.py")
        local targetfile = path.join(gen_dir, "v8_" .. path.basename(sourcefile) .. ".cpp")
        depend.on_changed(function ()
            os.vrunv("python", {script_1, sourcefile, "--output-dir", gen_dir})
        end, {files = {sourcefile, script_1, script_2, script_3}})

        target:add("files", targetfile, { generated = true })
    end)
rule_end()

target("interface")
    if get_config("use_shared") then
        set_kind("shared")
    else
        set_kind("static")
    end

    add_rules("gen_v8_bindings", {order = true})

    add_defines(
        "NOMINMAX"
    )

    add_includedirs(
        path.join(os.scriptdir(), "."),
        path.join(os.scriptdir(), ".."),
        {public = true}
    )

    add_headerfiles("**.h")
    add_files(
        "dao.cpp",
        "dao.json",
        "driver_loader.cpp",
        "driver_loader.json",
        "event.cpp",
        "event.json"
    )

    add_deps(
        "base",
        "embedder",
        {public = true}
    )
    add_packages(
        "abseil",
        "spdlog",
        "lexbor",
        {public = true}
    )

    on_clean(function (target)
        import("core.project.config")

        local gen_dir = path.join(config.builddir(), "gen")
        if os.isdir(gen_dir) then
            os.rmdir(gen_dir)
        end
    end)
target_end()
