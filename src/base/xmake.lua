target("base")
    set_kind("headeronly")
    if get_config("use_shared") then
        add_defines("BUILDING_SHARED", {public = true})
    end
    add_includedirs("./", {public = true})
