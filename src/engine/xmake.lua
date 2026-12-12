---------------------------------------------------------------
--  engine target
---------------------------------------------------------------
target("engine")
set_kind("static")

add_deps("platform", "FastNoise2", "worldgen_json")

-- PUBLIC INCLUDE DIRS -------
add_includedirs("..", { public = true })

-- IMPLEMENTATION FILES -------
add_files(
	"core/*.cpp",
	"animation/*.cpp",
	"audio/*.cpp",
	"misc/*.cpp",
	"scene/*.cpp",
	"context/*.cpp",
	"ecs/*.cpp",
	"memory/*.cpp",
	"transform/*.cpp",
	"fade/*.cpp",
	"time/*.cpp",
	"weather/*.cpp",
	"math/*.cpp",
	"pcg/*.cpp",
	"paging/*.cpp",
	"diagnostics/*.cpp",

	-- GEOMETRY FILES -------
	"geometry/meshing/*.cpp",
	"geometry/projection/*.cpp",
	"geometry/ground/*.cpp",

	-- renderer files
	"renderer/*.cpp",
	"renderer/lighting/*.cpp",
	"renderer/shaders/*.cpp",
	"renderer/icons/*.cpp",
	"renderer/texture/*.cpp",
	"renderer/model/*.cpp",
	"renderer/skybox/*.cpp",
	"renderer/clouds/*.cpp",
	"renderer/fog/*.cpp",
	"renderer/gizmos/*.cpp",
	"renderer/shadows/*.cpp",
	"renderer/material/*.cpp",
	"renderer/passes/*.cpp",
	"renderer/primitives/*.cpp",
	"renderer/compute/*.cpp",
	"renderer/imposter/*.cpp",

	-- Math files
	"math/noise/OpenSimplex2S.cpp",
	"math/noise/perlin.cpp",

	-- content files
	"content/cache/*.cpp",
	"content/loaders/*.cpp",
	"content/io/*.cpp",

	-- resources files
	"resources/*.cpp",
	"resources/textures/*.cpp",

	-- PCG files
	"pcg/operators/*.cpp",
	"pcg/constraints/constraint_system.cpp",
	"pcg/terrain/*.cpp",
	"pcg/graph/*.cpp",
	"pcg/texture/*.cpp",
	"pcg/procmodel/*.cpp",
	"pcg/procmodel/descriptor/*.cpp",
	"pcg/procmodel/model_graph/*.cpp",
	"pcg/procmodel/generator/*.cpp",
	"pcg/procmodel/generator/operations/*.cpp",
	"pcg/procmodel/instantiator/*.cpp",
	"pcg/procmodel/validation/*.cpp",
	"pcg/points/*.cpp",
	"pcg/procworld/*.cpp",
	"pcg/procworld/instancing/*.cpp",
	"pcg/water/*.cpp",
	"pcg/pipeline/*.cpp"
)

-- HEADER FILES -------
add_headerfiles(
	"core/*.h",
	"audio/*.h",
	"scene/*.h",
	"context/*.h",
	"ecs/*.h",
	"memory/*.h",
	"transform/*.h",
	"fade/*.h",
	"time/*.h",
	"weather/*.h",
	"math/*.h",
	"pcg/*.h",
	"diagnostics/*.h",

	-- renderer files
	"animation/*.h",
	"renderer/*.h",
	"renderer/lighting/*.h",
	"renderer/shaders/*.h",
	"renderer/icons/*.h",
	"renderer/compute/*.h",
	"renderer/imposter/*.h",
	"renderer/texture/*.h",
	"renderer/model/*.h",
	"renderer/skybox/*.h",
	"renderer/clouds/*.h",
	"renderer/fog/*.h",
	"renderer/gizmos/*.h",
	"renderer/shadows/*.h",
	"renderer/material/*.h",
	"renderer/passes/*.h",
	"renderer/primitives/*.h",

	-- math files
	"math/noise/stb_perlin.h",
	"math/noise/perlin.h",

	-- geometry files
	"geometry/meshing/*.h",
	"geometry/projection/*.h",

	-- content files
	"content/cache/*.h",
	"content/loaders/*.h",
	"content/io/*.h",

	-- resource files
	"resources/*.h",
	"resources/textures/*.h",

	-- procmodel files
	"pcg/procmodel/*.h",
	"pcg/procmodel/descriptor/*.h",
	"pcg/procmodel/generator/*.h",
	"pcg/procmodel/generator/operations/*.h",
	"pcg/procmodel/instantiator/*.h",
	"pcg/procmodel/model_graph/*.h",
	"pcg/procmodel/validation/*.h",
	"pcg/procworld/*.h",
	"pcg/procworld/instancing/*.h",
	"pcg/water/*.h",
	"pcg/pipeline/*.h"
)

add_rules("shaderc.build")
add_files("$(projectdir)/src/assets/shaders/**.sc")
remove_files("$(projectdir)/src/assets/shaders/varying*.sc")

add_packages(
	"boost",
	"libsdl2",
	"bgfx",
	"glm",
	"imgui",
	"libsdl2_ttf",
	"portaudio",
	"tinygltf",
	"nlohmann_json",
	"entt",
	"assimp",
	"ozz-animation",
	"meshoptimizer",
	"pcg-cpp"
)

if is_mode("debug") then
	add_links("bimg_decodeDebug", "bimg_encodeDebug")
else
	add_links("bimg_decodeRelease", "bimg_encodeRelease")
end
add_defines("BGFX_STATIC_LIB")

-- macOS specific frameworks that BGFX needs
if is_plat("macosx") then
	add_frameworks("Metal", "MetalKit", "QuartzCore")
end
target_end()

--───────────────────────────────────────────────────────────
--  SHADERC RULE – self-contained shader compiler
--───────────────────────────────────────────────────────────
rule("shaderc.build")
set_extensions(".sc", ".vert", ".frag", ".comp")

before_buildcmd_file(function(target, batchcmds, shaderfile, opt)
	-- shaderc exe ------------------------------------------------------------
	local exe = target:data("shaderc_exe")
	if not exe then
		import("lib.detect.find_program")

		-- print("Searching for shaderc in system PATH...")
		exe = find_program("shaderc") or find_program("shadercRelease") or find_program("shadercDebug")

		if not exe then
			print("Shaderc not found in PATH. Now searching inside the bgfx package...")
			local bgfx = target:pkg("bgfx")
			if bgfx then
				-- a target's package takes no subdirectory, and shaderc fails
				-- find_program's run check: look for the file itself
				local bin = path.join(bgfx:installdir(), "bin")
				print("Checking in BGFX bin directory:", bin)

				for _, name in ipairs({ "shaderc", "shadercRelease", "shadercDebug" }) do
					local candidate = path.join(bin, name .. (is_host("windows") and ".exe" or ""))
					if os.isfile(candidate) then
						exe = candidate
						break
					end
				end
			else
				print("BGFX package not available on target.")
			end
		end

		assert(exe, "shaderc executable not found; rebuild bgfx with tools=true")
		target:data_set("shaderc_exe", exe)
	end

	-- skip non-shader files ---------------------------------------------------
	local fname = path.filename(shaderfile)
	if fname:startswith("varying") then
		return
	end

	local stype = fname:match("^vs_") and "vertex"
		or fname:match("^fs_") and "fragment"
		or fname:match("^cs_") and "compute"
	if not stype then
		return
	end

	-- varying files -----------------------------------------------------------
	local shader_root = path.join(os.projectdir(), "src/assets/shaders")

	-- default varying file (not used)
	local varying = path.join(shader_root, "varying.def.sc")

	-- dispatch table – new varying files here go here
	local map = {
		imgui = "varying_imgui.def.sc",
		skybox = "varying_skybox.def.sc",
		terrain = "varying_terrain_pbr.def.sc",
		terrain_tiles = "varying_terrain_tiles.def.sc",
		far_terrain = "varying_far_terrain.def.sc",
		sky_shell = "varying_sky_shell.def.sc",
		splat = "varying_splat.def.sc",
		shadow = "varying_shadow.def.sc",
		water = "varying_water.def.sc",
		gltf = "varying_gltf.def.sc",
		default = "varying_default.def.sc",
		debug = "varying_debug.def.sc",
		materials = "varying_materials.def.sc",
		selection = "varying_default.def.sc",
		gizmo = "varying_gizmo.def.sc",
		sky_light = "varying_fullscreen.def.sc",
		ssao = "varying_fullscreen.def.sc",
		volumetric_cloud = "varying_fullscreen.def.sc",
		height_fog = "varying_fullscreen.def.sc",
		selection_outline = "varying_fullscreen.def.sc",
		hdr_layer = "varying_fullscreen.def.sc",
		pre_pass = "varying_pre_pass.def.sc",
		pick = "varying_pre_pass.def.sc",
		imposter = "varying_imposter.def.sc",
	}

	-- pick the longest key found anywhere in the relative path (pairs has no
	-- order, and "terrain_tiles" must win over "terrain")
	local rel = path.relative(shaderfile, shader_root)
	local matched = ""
	for key, file in pairs(map) do
		if #key > #matched and rel:find(key, 1, true) then
			matched = key
			varying = path.join(shader_root, file)
		end
	end

	-- compute shaders have no varyings
	if stype == "compute" then
		varying = nil
	else
		assert(os.isfile(varying), "No varying file for shader '" .. fname .. "'\n  selected: " .. varying)
	end

	-- output bin -------------------------------------------------------------
	local binname = fname:gsub("%.sc$", ".bin")

	-- backend matrix ---------------------------------------------------------
	local matrix = {
		{ platform = "windows", profile = "s_5_0", folder = "dx11" },
		{ platform = "windows", profile = "s_5_0", folder = "dx12" },
		{ platform = "linux", profile = "440", folder = "glsl" },
		{ platform = "linux", profile = "spirv", folder = "spirv" },
		{ platform = "osx", profile = "metal", folder = "metal" },
		{ platform = "android", profile = "spirv", folder = "spirv" },
	}
	local current = is_plat("windows") and "windows"
		or is_plat("macosx") and "osx"
		or is_plat("linux") and "linux"
		or is_plat("android") and "android"
		or ""
	local backends = {}
	for _, b in ipairs(matrix) do
		if b.platform == current then
			table.insert(backends, b)
		end
	end
	if #backends == 0 then
		print("Warning: No backend for platform '" .. current .. "', default GL.")
		table.insert(backends, { platform = "linux", profile = "440", folder = "glsl" })
	end

	-- fenerate for each backend ----------------------------------------------
	for _, backend in ipairs(backends) do
		local outdir = path.join(target:targetdir(), "assets/shaders", backend.folder)
		batchcmds:mkdir(outdir)
		local outfile = path.join(outdir, binname)

		-- build args -------------------------------------------------------------
		local args = {
			"--platform",
			backend.platform,
			"--type",
			stype,
			"--profile",
			backend.profile,
			"-i",
			path.join(os.projectdir(), "thirdparty/bgfx_utils/common"),
			"-i",
			path.join(os.projectdir(), "thirdparty/bgfx_utils/src"),
			"-f",
			shaderfile,
			"-o",
			outfile,
		}
		if varying then
			table.insert(args, "--varyingdef")
			table.insert(args, varying)
		end
		-- Print shader file progress
		batchcmds:show_progress(
			opt.progress,
			"[shaderc] %-15s → %-20s | varying: %s",
			fname,
			backend.folder,
			varying and path.basename(varying) or "none"
		)
		batchcmds:vrunv(exe, args)
		batchcmds:set_depmtime(os.mtime(outfile))
	end

	batchcmds:add_depfiles(shaderfile, varying or shaderfile)
end)
