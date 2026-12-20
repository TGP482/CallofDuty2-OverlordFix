newoption {
    trigger     = "with-version",
    value       = "STRING",
    description = "Current version",
}

workspace "COD2OverlordFix"
   configurations { "Release", "Debug" }
   architecture "x86"
   location "build"
   cppdialect "C++latest"
   kind "SharedLib"
   language "C++"
   targetdir "bin/%{cfg.buildcfg}"
   targetextension ".asi"
   -- /FS: parallel cl.exe runs share one .pdb.
   buildoptions { "/dxifcInlineFunctions-", "/FS" }

   -- rc.exe drops /D values with spaces, so the resource reads a generated header.
   local rscStrings = {
      { "CompanyName",      "COD2OverlordFix" },
      { "LegalCopyright",   "MIT license" },
      { "InternalName",     "COD2OverlordFix" },
      { "ProductName",      "COD2OverlordFix" },
      { "OriginalFilename", "COD2OverlordFix.asi" },
      { "FileDescription",  "Call of Duty 2 Overlord Fix" },
      { "UpdateUrl",        "https://github.com/TGP482/CallofDuty2-OverlordFix" },
   }

   -- tonumber strips the leading zero, RC reads 09 as octal.
   local major = tonumber(os.date("%d"))
   local minor = tonumber(os.date("%m"))
   local build = tonumber(os.date("%Y"))
   local revision = tonumber(os.date("%H") .. os.date("%M"))

   if _OPTIONS["with-version"] then
      local t = {}
      for i in _OPTIONS["with-version"]:gmatch("([^.]+)") do
         t[#t + 1], _ = i:gsub("%D+", "")
      end
      while #t < 4 do t[#t + 1] = 0 end
      major    = math.min(tonumber(t[1]), 255)
      minor    = math.min(tonumber(t[2]), 255)
      build    = math.min(tonumber(t[3]), 65535)
      revision = math.min(tonumber(t[4]), 65535)
   end

   local nRelease = 2
   local szVersion = _OPTIONS["with-version"] and ("V" .. major) or ("V" .. nRelease .. " DEV")

   local githash = ""
   local f = io.popen("git rev-parse --short HEAD")
   if f then
      githash = f:read("*a"):gsub("%s+", "")
      f:close()
   end

   local productVersion = major .. "." .. minor .. "." .. build .. "." .. revision
   if githash ~= "" then
      productVersion = productVersion .. "-" .. githash
   end

   table.insert(rscStrings, { "FileVersion", major .. "." .. minor .. "." .. build })
   table.insert(rscStrings, { "ProductVersion", productVersion })
   table.insert(rscStrings, { "GitSHA1", githash })

   local rscNumbers = {
      { "FileVersion_MAJOR", major },
      { "FileVersion_MINOR", minor },
      { "FileVersion_BUILD", build },
      { "FileVersion_REVISION", revision },
   }

   local header = { "#pragma once" }
   for _, kv in ipairs(rscStrings) do
      defines { "rsc_" .. kv[1] .. "=\"" .. kv[2] .. "\"" }
      table.insert(header, "#undef rsc_" .. kv[1])
      table.insert(header, "#define rsc_" .. kv[1] .. " \"" .. kv[2] .. "\"")
   end
   for _, kv in ipairs(rscNumbers) do
      defines { "rsc_" .. kv[1] .. "=" .. kv[2] }
      table.insert(header, "#undef rsc_" .. kv[1])
      table.insert(header, "#define rsc_" .. kv[1] .. " " .. kv[2])
   end
   io.writefile("source/resources/VersionDefs.h", table.concat(header, "\n") .. "\n")

   defines { "rsc_GitSHA1W=L\"" .. githash .. "\"" }
   defines { "rsc_Version=\"" .. szVersion .. "\"" }
   defines { "rsc_VersionW=L\"" .. szVersion .. "\"" }

   defines { "_CRT_SECURE_NO_WARNINGS" }

   includedirs { "source" }
   includedirs { "source/includes" }
   files { "source/**.h", "source/**.hpp", "source/**.cpp", "source/**.hxx", "source/**.ixx" }
   files { "source/resources/Versioninfo.rc" }

   includedirs { "external/hooking" }
   includedirs { "external/injector/include" }
   includedirs { "external/injector/safetyhook/include" }
   includedirs { "external/injector/zydis" }
   includedirs { "external/inireader" }
   includedirs { "external/imgui" }
   includedirs { "external/smaa" }
   files { "external/hooking/Hooking.Patterns.h", "external/hooking/Hooking.Patterns.cpp" }
   -- Globbing the submodules silently drops safetyhook and zydis, so list them.
   files { "external/injector/safetyhook/include/safetyhook.hpp" }
   files {
      "external/injector/safetyhook/src/allocator.cpp",
      "external/injector/safetyhook/src/easy.cpp",
      "external/injector/safetyhook/src/inline_hook.cpp",
      "external/injector/safetyhook/src/mid_hook.cpp",
      "external/injector/safetyhook/src/os.windows.cpp",
      "external/injector/safetyhook/src/utility.cpp",
      "external/injector/safetyhook/src/vmt_hook.cpp",
   }
   files { "external/injector/zydis/Zydis.h", "external/injector/zydis/Zydis.c" }
   files {
      "external/imgui/imgui.cpp",
      "external/imgui/imgui_draw.cpp",
      "external/imgui/imgui_tables.cpp",
      "external/imgui/imgui_widgets.cpp",
      "external/imgui/backends/imgui_impl_dx9.cpp",
   }
   files { "data/plugins/*.ini" }

   -- SDL3 built static from the submodule, with the file list of its own Visual C++ project.
   local sdlProject = io.readfile("external/SDL/VisualC/SDL/SDL.vcxproj")
   if sdlProject then
      for sdlFile in sdlProject:gmatch('ClCompile Include="%.%.\\%.%.\\([^"]+)"') do
         if not sdlFile:find("pch", 1, true) then
            files { "external/SDL/" .. (sdlFile:gsub("\\", "/")) }
         end
      end
   end
   includedirs { "external/SDL/include" }

   filter "files:external/SDL/**"
      -- Per file includedirs never reach the vcxproj, options do.
      buildoptions { "/I\"$(ProjectDir)..\\external\\SDL\\include\\build_config\"", "/I\"$(ProjectDir)..\\external\\SDL\\src\"", "/utf-8" }
      defines { "SDL_RENDER_DISABLED", "SDL_GPU_DISABLED", "SDL_CAMERA_DISABLED", "_WINDOWS" }
      undefines { "UNICODE", "_UNICODE" }
   filter {}

   -- Text with accents: UTF-8 here, the game's fonts are Windows-1252.
   filter "files:source/gameplay/achievementlist.ixx"
      buildoptions { "/source-charset:utf-8", "/execution-charset:.1252" }
   filter {}

   links { "setupapi", "winmm", "imm32", "version" } -- SDL3

   characterset ("Unicode")

   pbcommands = {
      "for %%P in (\"!OFDIR!.\") do set \"OFDIR=%%~fP\"",
      "for %%S in (\"$(TargetPath)\") do (set \"OFSRC=%%~fS\" & set \"OFNAME=%%~nxS\")",
      "set \"OFDST=!OFDIR!\\!OFNAME!\"",
      -- No game install, nothing to copy; a fresh install has no plugins folder yet.
      "if not exist \"!OFDIR!\\..\\\" goto :OFDONE",
      "if not exist \"!OFDIR!\\\" mkdir \"!OFDIR!\"",
      "if /I \"!OFSRC!\"==\"!OFDST!\" goto :OFDONE",
      -- The running game locks the asi, fail loudly instead of keeping the old one.
      "copy /y \"!OFSRC!\" \"!OFDST!\" >nul || (echo COD2OverlordFix: could not replace \"!OFDST!\", close the game and build again & endlocal & exit /b 1)",
      "copy /y \"$(ProjectDir)..\\data\\plugins\\*.ini\" \"!OFDIR!\\\" >nul",
      ":OFDONE",
      "endlocal",
      "exit /b 0" }

   function setpaths (gamepath, exepath, pluginspath)
      pluginspath = pluginspath or "plugins/"
      if (gamepath) then
         local cmdcopy = {
            "setlocal EnableExtensions EnableDelayedExpansion",
            "set \"OFDIR=" .. (gamepath .. pluginspath):gsub("([^/\\])$", "%1/") .. "\"",
         }
         for _, cmd in ipairs(pbcommands) do
            table.insert(cmdcopy, cmd)
         end
         postbuildcommands (cmdcopy)
         debugdir (gamepath)
         if (exepath) then
            debugcommand (gamepath .. exepath)
            dir, file = exepath:match'(.*/)(.*)'
            debugdir (gamepath .. (dir or ""))
         end
      end
      targetdir ("bin")
   end

   filter "configurations:Debug"
      defines { "DEBUG" }
      symbols "On"

   filter "configurations:Release"
      defines { "NDEBUG" }
      optimize "On"
      staticruntime "On"

project "COD2OverlordFix"
   setpaths(os.getenv("COD2DIR") or "C:/Program Files (x86)/Steam/steamapps/common/Call of Duty 2/", "CoD2SP_s.exe", "plugins/")
