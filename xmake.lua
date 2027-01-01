-- Twin Wheels retains the original OBSE plugin filename for compatibility.
-- /d1trimfile strips the project folder from __FILE__ and std::source_location. The flag is wrapped in a TABLE so
-- xmake passes it as one quoted argument: a bare string is split on the path's spaces, and /d1trimfile:"<dir>"
-- reaches cl with the quote characters in the prefix, which then matches nothing (measured 2026-09-29). No trailing
-- separator. /PDBALTPATH:%_PDB% makes the debug directory record only the PDB's file name (it ships beside the DLL).
add_cxflags({"/d1trimfile:$(projectdir)"}, {force = true, expand = false})
add_shflags("/PDBALTPATH:%_PDB%", {force = true})

includes("lib/commonlibob64")

set_project("ImprovedWheelMenu")
local IWM_RELEASE = os.getenv("TWIN_WHEELS_VERSION") or "0.0.0"
set_version(IWM_RELEASE)
set_license("GPL-3.0-or-later")
set_languages("c++23")
set_warnings("allextra")

add_rules("mode.debug", "mode.releasedbg")
add_requires("minhook v1.3.4")
add_rules("plugin.vsxmake.autoupdate")

target("ImprovedWheelMenu")
    add_rules("commonlibob64.plugin", {
        name = "ImprovedWheelMenu",
        author = "Robbert Brandsma, cfa911, ApocryphaRealm",
        description = "Twin Wheels for Steam Controller (Oblivion Remastered)"
    })
    add_syslinks("user32")
    add_packages("minhook")
    on_load(function (target)
        target:add("defines", "IWM_VERSION=\"" .. IWM_RELEASE .. "\"")
    end)
    add_files("src/**.cpp")
    add_headerfiles("src/**.h")
    add_includedirs("src")
    set_pcxxheader("src/core/pch.h")

-- Unit tests of the engine-free helpers (src/core/TextUtil.h and the other pure headers): xmake build Tests && xmake run Tests. Not part of the plugin and
-- not built by default.
target("Tests")
    set_kind("binary")
    set_default(false)
    set_languages("c++23")
    add_files("tests/*.cpp")
    add_includedirs("src")
