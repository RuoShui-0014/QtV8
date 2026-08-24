add_requires(
    "abseil",
    "simdutf"
)

target("interface")
    set_kind("static")

    add_includedirs(
        path.join(os.scriptdir(), "."),
        path.join(os.scriptdir(), ".."),
        { public = true }
    )

    add_headerfiles("**.h")
    add_files(
        "**.cpp"
    )

    add_deps(
        "base",
        "embedder",
        { public = true }
    )
    add_packages(
        "abseil",
        "simdutf",
        { public = true }
    )

    -- 生成v8 bindings
    on_config(function (target)
        import("core.project.config")

        local gen_dir = path.join(config.builddir(), "gen/v8_bindings")
        local script_dir = path.join(os.projectdir(), "src/tools/json_gen_cpp")
        local script_main = path.join(script_dir, "gen_json_binding.py")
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

        local root_dir = path.join(os.projectdir(), "src/interface")
        local json_files = os.files(path.join(root_dir, "**.json"))

        os.mkdir(gen_dir)

        for _, json_file in ipairs(json_files) do
            local basename = path.basename(json_file)
            local output_cpp = path.join(gen_dir, "v8_" .. basename .. ".cpp")
            local output_h = path.join(gen_dir, "v8_" .. basename .. ".h")

            local need_gen = false
            if not os.isfile(output_cpp) or not os.isfile(output_h) then
                need_gen = true
            else
                local json_mtime = os.mtime(json_file)
                local out_mtime = os.mtime(output_cpp)
                if json_mtime > out_mtime or gen_mtime > out_mtime then
                    need_gen = true
                end
            end

            if need_gen then
                cprint("${color.build.object}generating.v8 %s", json_file)
                os.execv("python", { script_main, json_file, "--root-dir", root_dir, "--output-dir", gen_dir })
            end

            -- 将生成的 .cpp 添加到编译目标（使用相对于项目根的路径）
            if os.isfile(output_cpp) then
                local rel_path = path.relative(output_cpp, os.projectdir())
                target:add("files", rel_path)
            end
        end

        target:add("includedirs", gen_dir, { public = true })
        target:add("files", "$(builddir)/gen/v8_bindings/**.cpp")
    end)

    on_clean(function (target)
        import("core.project.config")
        local gen_dir = path.join(config.builddir(), "gen/v8_bindings")
        if os.isdir(gen_dir) then
            os.rmdir(gen_dir)
        end
    end)
target_end()
