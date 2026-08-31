rule("base.config")
    on_config(function (target)
        if target:is_plat("windows") then
            target:add("defines", "OS_WIN", "NOMINMAX")
        elseif target:is_plat("linux") then
            target:add("defines", "OS_LINUX")
        elseif target:is_plat("macosx") then
            target:add("defines", "OS_MAC")
        end

        if is_mode("debug") then 
            target:add("defines", "DEBUG")
            target:add("rules",
                "plugin.compile_commands.autoupdate",
                { outputdir = ".vscode" }
            )
        else
            target:add("defines", "NDEBUG")
        end

        -- —— 工具链 & 运行时 ——
        local rtti = target:extraconf("rules", "base.config", "rtti")
        local exceptions = target:extraconf("rules", "base.config", "exceptions")
        local unused_result = target:extraconf("rules", "base.config", "unused_result")
        if target:is_plat("windows") then
            target:add(
                "cxflags",
                "/Zc:__cplusplus",
                "/utf-8",
                rtti and "/GR" or "/GR-",
                exceptions and "/EHsc" or "/EHsc-",
                { tools = { "clang_cl", "cl" } }
            )
            target:add(
                "cxflags",
                unused_result and "/W3" or "/W2",
                { tools = { "cl" } }
            )
            target:add(
                "cxflags",
                unused_result and "-Wunused-result" or "-Wno-unused-result",
                { tools = { "clang_cl" } }
            )
        else
            target:add(
                "cxflags",
                rtti and "-frtti" or "-fno-rtti",
                exceptions and "-fexceptions" or "-fno-exceptions",
                unused_result and "-Wunused-result" or "-Wno-unused-result"
            )
        end

        if is_mode("release") then
            target:set("policy","build.optimization.lto", true)
            target:add(
                "cxflags",
                "-Wno-unused-command-line-argument",
                { tools = { "clang_cl" } }
            )
        end
    end)
rule_end()