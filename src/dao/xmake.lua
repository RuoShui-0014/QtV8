namespace("dao", function ()

includes("base")

target("dao.base", function ()
    set_kind("static")
    
    add_files("dao.base.cppm")

    add_deps("base.module")
end)

end)