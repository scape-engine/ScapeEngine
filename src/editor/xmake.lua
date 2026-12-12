---------------------------------------------------------------
--  editor target
---------------------------------------------------------------
target("scape")
set_kind("binary")
set_default(true)

add_deps("engine", "platform", "sample_game", "FastNoise2", "implot", "imgui-node-editor", "ImGuiFileDialog")

add_includedirs("..", "vendor", "systems")

add_files(
	"main.cpp",
	"*.cpp",
	"runtime/*.cpp",
	"gui/*.cpp",
	"gui/inspectables/*.cpp",
	"gui/search/*.cpp",
	"gui/utils/*.cpp",
	"gui/graph/*.cpp",
	"gui/modals/*.cpp",
	"gui/components/*.cpp",
	"gui/viewport/*.cpp",
	"gui/styles/*.cpp",
	"gui/icons/*.cpp",
	"systems/*.cpp",
	"project/*.cpp",
	"registry/*.cpp",
	"pipelines/*.cpp",
	"gizmos/*.cpp",
	"camera/*.cpp"
)

add_files("vendor/imgui/imgui_impl_bgfx.cpp", "vendor/imguizmo/*.cpp")

add_headerfiles(
	"runtime/*.h",
	"gui/*.h",
	"gui/inspectables/*.h",
	"gui/utils/*.h",
	"gui/graph/*.h",
	"gui/search/*.h",
	"gui/viewport/*.h",
	"gui/modals/*.h",
	"gui/components/*.h",
	"gui/styles/*.h",
	"gui/icons/*.h",
	"systems/*.h",
	"project/*.h",
	"registry/*.h",
	"pipelines/*.h",
	"gizmos/*.h",
	"camera/*.h"
)

add_packages(
	"imgui",
	"boost",
	"libsdl2",
	"bgfx",
	"glm",
	"libsdl2_ttf",
	"portaudio",
	"efsw",
	"nlohmann_json",
	"reflect-cpp",
	"entt",
	"pcg-cpp"
)

if is_plat("windows") then
    add_files("resources/app/scape.rc")
end

-- copy all assets
after_build(function(target)
	local bindir = target:targetdir()
	os.cp("src/assets/textures", path.join(bindir, "assets/textures"))
	os.cp("src/assets/audio", path.join(bindir, "assets/audio"))
	-- os.cp nests into a folder that already exists
	os.tryrm(path.join(bindir, "resources/icons"))
	os.cp("src/editor/resources/icons", path.join(bindir, "resources/icons"))
	os.cp("src/editor/resources/fonts", path.join(bindir, "resources/fonts"))
	os.cp("src/editor/resources/app", path.join(bindir, "resources/app"))

	-- Shader graphs compile in the editor (ShaderGraphCompiler): shaderc and
	-- the headers their shaders include, laid out as in the source tree
	local tools = path.join(bindir, "tools/shaderc")
	local exe_suffix = is_host("windows") and ".exe" or ""
	local bgfx = target:pkg("bgfx")
	if bgfx then
		for _, name in ipairs({ "shaderc", "shadercRelease", "shadercDebug" }) do
			local exe = path.join(bgfx:installdir(), "bin", name .. exe_suffix)
			if os.isfile(exe) then
				os.cp(exe, path.join(tools, "shaderc" .. exe_suffix))
				break
			end
		end
	end
	local include = path.join(tools, "include")
	os.tryrm(include)
	os.cp("thirdparty/bgfx_utils/common/*.sh", path.join(include, "bgfx_utils/common/"))
	os.cp("thirdparty/bgfx_utils/src/*.sh", path.join(include, "bgfx_utils/src/"))
	os.cp("src/assets/shaders/includes", path.join(include, "shaders/includes"))
	os.mkdir(path.join(include, "shaders/materials"))
	os.cp("src/assets/shaders/varying_materials.def.sc", path.join(include, "shaders/"))
end)
add_defines("SDL_MAIN_HANDLED", "DISPLAY_GRAPHICAL")
target_end()

