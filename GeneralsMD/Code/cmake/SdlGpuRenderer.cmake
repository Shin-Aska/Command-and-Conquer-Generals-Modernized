#	Copyright 2026 İlyas Akın
#	Additional terms under GNU GPL section 7 apply: see LICENSE.md.
#
#	This program is free software: you can redistribute it and/or modify
#	it under the terms of the GNU General Public License as published by
#	the Free Software Foundation, either version 3 of the License, or
#	(at your option) any later version.
#
#	This program is distributed in the hope that it will be useful,
#	but WITHOUT ANY WARRANTY; without even the implied warranty of
#	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
#	GNU General Public License for more details.
#
#	You should have received a copy of the GNU General Public License
#	along with this program.  If not, see <http://www.gnu.org/licenses/>.
# SDL3 renderer construction, shared by the game and ZH_SDL_GPU_ONLY builds.
# No engine, input, audio, video-decoder or native Direct3D target belongs here.
include_guard(GLOBAL)

option(ZH_SDL_GPU_USE_VULKAN_EXTENSIONS "Use the project's SDL Vulkan extensions when available" ON)

function(zh_add_shader_generators)
  # Header-only users need native layouts/policies without building a GPU backend.
  add_library(sdlgpu_headers INTERFACE)
  target_include_directories(sdlgpu_headers INTERFACE
    ${CMAKE_CURRENT_SOURCE_DIR}/GameEngineDevice/Include
    ${CMAKE_CURRENT_SOURCE_DIR}/GameEngineDevice/Include/Renderer/SDL3
    ${CMAKE_CURRENT_SOURCE_DIR}/Libraries/Include ${WW}/WW3D2)
  # Shared post chain parsing, constant layout, and shader source; no graphics API dependency.
  add_library(postprocess STATIC ${WW}/WW3D2/postprocess.cpp ${WW}/WW3D2/postshader.cpp)
  set_target_properties(postprocess PROPERTIES CXX_STANDARD 17)
  target_include_directories(postprocess PUBLIC ${WW}/WW3D2)

  # ---- ffshader -------------------------------------------------------------
  # The fixed-function texture stages written out as HLSL, phase 2's replacement for
  # combiners D3D11 does not have.  Its own library because it is string building over
  # a description and nothing else: the test links this alone rather than all of WW3D2.
  add_library(ffshader STATIC ${WW}/WW3D2/ffshader.cpp)
  set_target_properties(ffshader PROPERTIES CXX_STANDARD 17)
  target_include_directories(ffshader PUBLIC ${WW}/WW3D2)

  # ---- ffvertex -------------------------------------------------------------
  # The other half of the same job: the fixed-function vertex pipeline as HLSL.  It
  # generates for both profiles so the D3D9 form can be compared against the pipeline
  # it replaces before the D3D11 one is trusted.
  add_library(ffvertex STATIC ${WW}/WW3D2/ffvertex.cpp)
  set_target_properties(ffvertex PROPERTIES CXX_STANDARD 17)
  target_include_directories(ffvertex PUBLIC ${WW}/WW3D2)

  # ---- engineshader ---------------------------------------------------------
  # The shipped .vso and .pso files transcribed as HLSL, for the draws that bind one
  # of the engine's own shaders and set no fixed-function state a generator could read.
  # Its own library for the same reason ffvertex is: string building over an enum, and
  # the test compiles what it writes without a device anywhere near it.
  add_library(engineshader STATIC ${WW}/WW3D2/engineshader.cpp)
  set_target_properties(engineshader PROPERTIES CXX_STANDARD 17)
  target_include_directories(engineshader PUBLIC ${WW}/WW3D2)
  target_link_libraries(engineshader PUBLIC ffshader)
  if((ZH_SDL_GPU_ONLY OR ZH_GAME_RENDERER STREQUAL "SDL_GPU") AND ZH_SDL_GPU_DRIVER STREQUAL "vulkan")
    target_compile_definitions(engineshader PRIVATE ZH_SDL_GPU_VULKAN=1)
  endif()
  target_include_directories(engineshader PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/Libraries/Include)

endfunction()

function(zh_add_sdl_gpu_renderer)
  zh_add_sdl_gpu_dependencies()
  set(_sdl_native ${CMAKE_CURRENT_SOURCE_DIR}/GameEngineDevice/Source/Renderer/SDL3)
  # Only the three cells used by the procedural shrubs are needed by the
  # native renderer. The standalone preview also uses these without a VFS.
  set(shrub_atlas "${CMAKE_CURRENT_SOURCE_DIR}/Data/Art/Textures/ReforgedFoliage.tga")
  set(shrub_script "${CMAKE_CURRENT_SOURCE_DIR}/cmake/ShrubTiles.cmake")
  set(shrub_tiles "${CMAKE_CURRENT_BINARY_DIR}/sdlgpu-sidecar/ShrubTiles.inc")
  add_custom_command(OUTPUT "${shrub_tiles}"
    COMMAND "${CMAKE_COMMAND}" "-DATLAS=${shrub_atlas}" "-DOUT=${shrub_tiles}"
            -P "${shrub_script}"
    DEPENDS "${shrub_atlas}" "${shrub_script}" VERBATIM)
  # This is the single native implementation source list, shared with target-only builds.
  add_library(sdlgpu STATIC
    ${_sdl_native}/Backend/SdlGpuDevice.cpp
    ${_sdl_native}/VegetationCover.cpp "${shrub_tiles}"
    ${_sdl_native}/VegetationPlants.cpp
    ${_sdl_native}/VegetationPlanting.cpp
    ${_sdl_native}/VegetationEvents.cpp
    ${_sdl_native}/VegetationGpu.cpp
    ${_sdl_native}/FireVolume.cpp
    ${_sdl_native}/VegetationTypes.cpp
    ${_sdl_native}/VegetationSurface.cpp
    ${_sdl_native}/SdlCreationLog.cpp
    ${_sdl_native}/SdlGpuFrame.cpp
    ${_sdl_native}/SdlGpuFrameBatch.cpp
    ${_sdl_native}/SdlGpuFramePathTracing.cpp
    ${_sdl_native}/SdlGpuFrameSmoke.cpp
    ${_sdl_native}/SdlGpuFrameSunShadow.cpp
    ${_sdl_native}/SdlGpuStorage.cpp
    ${_sdl_native}/SdlHardwareRayTracing.cpp
    ${_sdl_native}/SdlPipelineCache.cpp
    ${_sdl_native}/SdlPostAtmosphere.cpp
    ${_sdl_native}/SdlPostDistortion.cpp
    ${_sdl_native}/SdlPostOcclusion.cpp
    ${_sdl_native}/SdlPostProcess.cpp
    ${_sdl_native}/SdlPostSceneEffects.cpp
    ${_sdl_native}/SdlPostShader.cpp
    ${_sdl_native}/SdlProgramCache.cpp
    ${_sdl_native}/SdlSceneCapture.cpp
    ${_sdl_native}/SdlWaterRayShader.cpp)
  add_library(ZH::SdlGpu ALIAS sdlgpu)
  set_target_properties(sdlgpu PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES)
  target_include_directories(sdlgpu PRIVATE ${_sdl_native} ${CMAKE_CURRENT_BINARY_DIR}/sdlgpu-sidecar)
  # These API-neutral shader declarations are used by public constant/layout headers.
  target_link_libraries(sdlgpu PUBLIC sdlgpu_headers SDL3::SDL3-static ffvertex postprocess sdl3shadercompile
    PRIVATE engineshader ffshader ${CMAKE_DL_LIBS})
  if(ZH_SDL_GPU_DRIVER STREQUAL "vulkan")
    target_compile_definitions(sdlgpu PRIVATE ZH_SDL_GPU_VULKAN=1)
  else()
    target_compile_definitions(sdlgpu PRIVATE ZH_SDL_GPU_METAL=1)
  endif()
  # The frame and adapter use the same interface for patched Vulkan, stock SDL and Metal.
  if(_zh_vulkan_sidecar AND ZH_SDL_GPU_USE_VULKAN_EXTENSIONS)
    set_property(TARGET sdlgpu PROPERTY ZH_SDL_GPU_HAS_VULKAN_SIDECAR TRUE)
    target_compile_definitions(sdlgpu PRIVATE ZH_SDL_GPU_VULKAN_SIDECAR=1)
    target_sources(sdlgpu PRIVATE
      ${_sdl_native}/Backend/SdlVulkanExtensions.cpp
      ${_sdl_native}/Backend/SdlVulkanWaterRays.cpp
      ${_sdl_native}/Backend/SdlHardwareSunShadow.cpp
      ${_sdl_native}/Backend/SdlWaterRayFilter.cpp)
  else()
    target_sources(sdlgpu PRIVATE ${_sdl_native}/Backend/SdlGpuFallback.cpp)
  endif()
  add_executable(sdlgpu_standalone_smoke ${CMAKE_CURRENT_SOURCE_DIR}/Tests/SdlGpuStandaloneSmoke.cpp)
  target_link_libraries(sdlgpu_standalone_smoke PRIVATE sdlgpu)
  set_target_properties(sdlgpu_standalone_smoke PROPERTIES CXX_STANDARD 17)
  add_test(NAME sdlgpu_standalone_smoke COMMAND sdlgpu_standalone_smoke)
  add_test(NAME sdlgpu_backend_selection COMMAND sdlgpu_standalone_smoke
    --check-extensions $<BOOL:$<TARGET_PROPERTY:sdlgpu,ZH_SDL_GPU_HAS_VULKAN_SIDECAR>>)
  set_tests_properties(sdlgpu_backend_selection PROPERTIES ENVIRONMENT
    "ZH_HARDWARE_SUN_SHADOW=1;ZH_HARDWARE_WATER_REFLECTIONS=0;ZH_HARDWARE_WATER_PATH_TRACING=1")
  if(ZH_PLATFORM_WINDOWS AND NOT ZH_TARGET_WINDOWS_ARM64)
    add_test(NAME sdlgpu_vulkan_device_smoke COMMAND sdlgpu_standalone_smoke --gpu)
  endif()

  # Standalone only. Also available when configuring with ZH_SDL_GPU_ONLY.
  if(ZH_SDL_GPU_DRIVER STREQUAL "vulkan" AND (ZH_PLATFORM_LINUX OR ZH_PLATFORM_WINDOWS))
    add_subdirectory(Tools/vegetation_gpu EXCLUDE_FROM_ALL)
  endif()
endfunction()

function(zh_add_sdl_gpu_dependencies)
  # SDL3 static, and only the subsystems decision 3 uses.  On: video (window, events, message boxes),
  # GPU (the renderer - Metal on macOS, Vulkan on Linux) and dialog (the first launch's folder chooser,
  # PosixMain.cpp: NSOpenPanel on macOS, the portal or zenity on Linux; with it off, SDL answers every
  # dialog at once with "not built with dialog support", and the chooser quit before showing anything).
  # Off: audio (miniaudio has that job), render (SDL's 2D renderer; D4 uses the GPU API directly),
  # camera, joystick, haptic, hidapi, power, sensor and tray, and the OpenGL/GLES video drivers, which
  # the GPU API does not use.  Tests, examples and install are off.
  foreach(_sdl_off SDL_SHARED SDL_TEST_LIBRARY SDL_TESTS SDL_EXAMPLES SDL_INSTALL SDL_UNINSTALL
                   SDL_AUDIO SDL_RENDER SDL_CAMERA SDL_JOYSTICK SDL_HAPTIC SDL_HIDAPI SDL_POWER
                   SDL_SENSOR SDL_TRAY SDL_OPENGL SDL_OPENGLES)
    set(${_sdl_off} OFF CACHE BOOL "" FORCE)
  endforeach()
  foreach(_sdl_on SDL_STATIC SDL_VIDEO SDL_GPU SDL_DIALOG)
    set(${_sdl_on} ON CACHE BOOL "" FORCE)
  endforeach()
  set(_zh_vulkan_sidecar FALSE)
  if(ZH_SDL_GPU_DRIVER STREQUAL "vulkan")
    file(STRINGS ${LIBSRC}/SDL3/src/gpu/vulkan/SDL_gpu_vulkan.c _zh_vulkan_sidecar
      REGEX "include.*SDL_gpu_vulkan_rayquery.inc")
  endif()
  set(_zh_vulkan_sidecar "${_zh_vulkan_sidecar}" PARENT_SCOPE)
  if(_zh_vulkan_sidecar)
    # Only an already-patched SDL implementation consumes these optional project sidecars.
    # Vanilla SDL remains untouched and builds the ordinary Vulkan backend without them.
    foreach(_sidecar SDL_gpu_vulkan_pipeline_cache.inc SDL_gpu_vulkan_rayquery.h SDL_gpu_vulkan_rayquery.inc
                     SDL_gpu_vulkan_particles.h SDL_gpu_vulkan_particles.inc
                     SDL_gpu_vulkan_water_ray_filter.h SDL_gpu_vulkan_water_ray_filter.inc)
      configure_file("${LIBSRC}/${_sidecar}" "${LIBSRC}/SDL3/src/gpu/vulkan/${_sidecar}" COPYONLY)
      # A narrow include root avoids Libraries/Source/debug shadowing libstdc++'s debug headers.
      configure_file("${LIBSRC}/${_sidecar}" "${CMAKE_CURRENT_BINARY_DIR}/sdlgpu-sidecar/${_sidecar}" COPYONLY)
    endforeach()
  endif()
  # Only the selected GPU implementation belongs to this renderer's SDL dependency.
  # Windows' existing game keeps Win32 input/audio. This SDL instance only supplies
  # the optional GPU renderer, whose driver must not pull in D3D12.
  set(SDL_DIRECTX OFF CACHE BOOL "" FORCE)
  if(ZH_SDL_GPU_DRIVER STREQUAL "vulkan")
    set(SDL_VULKAN ON CACHE BOOL "" FORCE)
    set(SDL_METAL OFF CACHE BOOL "" FORCE)
  else()
    set(SDL_VULKAN OFF CACHE BOOL "" FORCE)
    set(SDL_METAL ON CACHE BOOL "" FORCE)
  endif()
  add_subdirectory(${LIBSRC}/SDL3 ${CMAKE_CURRENT_BINARY_DIR}/SDL3)

  # glslang (HLSL to SPIR-V) and SPIRV-Cross (SPIR-V to MSL), fetched and pinned by vendor.sh, with
  # only the parts decision 4 uses.  Their options are set inside a function so they stay out of the
  # rest of this file, and both are EXCLUDE_FROM_ALL: what gets built is what links against them.
  # Both read options with the old CMP0077 behaviour, under which option() ignores a normal
  # variable its parent set.  Without this, every setting below would silently not apply.
  set(CMAKE_POLICY_DEFAULT_CMP0077 NEW)
  set(BUILD_SHARED_LIBS OFF)
  set(ENABLE_HLSL ON)
  set(ENABLE_OPT OFF)
  set(ENABLE_SPIRV ON)
  set(ENABLE_GLSLANG_BINARIES OFF)
  set(ENABLE_PCH OFF)
  set(GLSLANG_TESTS OFF)
  set(GLSLANG_ENABLE_INSTALL OFF)
  set(BUILD_EXTERNAL OFF)
  add_subdirectory(${LIBSRC}/glslang ${CMAKE_CURRENT_BINARY_DIR}/glslang EXCLUDE_FROM_ALL)
  set(SPIRV_CROSS_CLI OFF)
  set(SPIRV_CROSS_ENABLE_TESTS OFF)
  set(SPIRV_CROSS_SHARED OFF)
  set(SPIRV_CROSS_STATIC ON)
  set(SPIRV_CROSS_ENABLE_HLSL OFF)
  set(SPIRV_CROSS_ENABLE_CPP OFF)
  set(SPIRV_CROSS_ENABLE_REFLECT OFF)
  set(SPIRV_CROSS_ENABLE_UTIL OFF)
  set(SPIRV_CROSS_ENABLE_MSL ON)
  set(SPIRV_CROSS_ENABLE_GLSL ON)
  set(SPIRV_CROSS_ENABLE_C_API ON)
  set(SPIRV_CROSS_SKIP_INSTALL ON)
  add_subdirectory(${LIBSRC}/SPIRV-Cross ${CMAKE_CURRENT_BINARY_DIR}/SPIRV-Cross EXCLUDE_FROM_ALL)

  # SDL_shadercross is one C file, built here rather than through its own CMakeLists, whose vendored
  # mode insists on DXC's source even with DXC off.  No SDL_SHADERCROSS_DXC: it takes the SPIR-V glslang
  # wrote.  DXIL (and so DXC) is not used.
  add_library(sdl3_shadercross STATIC ${LIBSRC}/SDL_shadercross/src/SDL_shadercross.c)
  target_include_directories(sdl3_shadercross PUBLIC ${LIBSRC}/SDL_shadercross/include)
  target_link_libraries(sdl3_shadercross PUBLIC SDL3::SDL3-static PRIVATE spirv-cross-c)

  # HLSL to SPIR-V to what a device takes, behind the one function that names the HLSL front end.
  add_library(sdl3shadercompile STATIC ${WW}/WW3D2/sdl3shadercompile.cpp
    ${WW}/WW3D2/sdl3shadercache.cpp ${WW}/WW3D2/sdl3storage.cpp)
  target_include_directories(sdl3shadercompile PUBLIC ${WW}/WW3D2)
  target_link_libraries(sdl3shadercompile PUBLIC SDL3::SDL3-static
    PRIVATE sdl3_shadercross glslang::glslang glslang::glslang-default-resource-limits)

  set_target_properties(sdl3shadercompile PROPERTIES CXX_STANDARD 17)
endfunction()
