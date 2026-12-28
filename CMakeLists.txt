cmake_minimum_required(VERSION 3.21)

project(Engine_999_V3 VERSION 1.4.0.2 LANGUAGES CXX RC)
if(MSVC)
 # Keep Ninja's /showIncludes parser independent of the Windows display language.
 # Existing compiler caches may contain a corrupted localized prefix.
 set(CMAKE_CL_SHOWINCLUDES_PREFIX "Note: including file: ")
 set(CMAKE_CXX_CL_SHOWINCLUDES_PREFIX "Note: including file: ")
 set(CMAKE_CXX_COMPILER_LAUNCHER "powershell.exe;-NoProfile;-NonInteractive;-ExecutionPolicy;Bypass;-File;${CMAKE_CURRENT_SOURCE_DIR}/Tools/InvokeMsvc.ps1")
endif()
include(CTest)
set(E999_NTC_HEADERS "${CMAKE_CURRENT_SOURCE_DIR}/out/deps/RTXNTC-0.10.0/source/RTXNTC-Library-35ec039503ef5e151c661beccc82390948dd5218/include")

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")

include(cmake/PhysX.cmake)

# DirectXTex (MIT, Tools/FetchDirectXTex.ps1): BC7 texture cooking/loading. DX11 enables
# the GPU BC7 encoder used by the editor's background cook; DX12 helpers are not used.
set(E999_DIRECTXTEX_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/out/deps/DirectXTex-may2026/source/DirectXTex-may2026")
if(NOT EXISTS "${E999_DIRECTXTEX_ROOT}/DirectXTex/DirectXTex.h")
  message(FATAL_ERROR "DirectXTex is missing. Run Tools/FetchDirectXTex.ps1.")
endif()
set(BUILD_TOOLS OFF CACHE BOOL "" FORCE)
set(BUILD_SAMPLE OFF CACHE BOOL "" FORCE)
set(BUILD_DX11 ON CACHE BOOL "" FORCE)
set(BUILD_DX12 OFF CACHE BOOL "" FORCE)
# OpenMP (vcomp) deadlocked process exit after cooking on the editor's worker thread;
# the GPU encoder is the normal path and the CPU fallback runs single-threaded.
set(BC_USE_OPENMP OFF CACHE BOOL "" FORCE)
# DirectXTex runs CompileShaders.cmd by bare name, which fails when
# NoDefaultCurrentDirectoryInExePath is set. Compile its GPU encoders here by absolute path.
set(E999_DIRECTXTEX_SHADERS "${CMAKE_BINARY_DIR}/deps/DirectXTexShaders")
set(E999_DIRECTXTEX_SHADER_SOURCE "${E999_DIRECTXTEX_ROOT}/DirectXTex/Shaders")
if(NOT EXISTS "${E999_DIRECTXTEX_SHADERS}/BC6HEncode_EncodeBlockCS.inc" OR "${E999_DIRECTXTEX_SHADER_SOURCE}/BC7Encode.hlsl" IS_NEWER_THAN "${E999_DIRECTXTEX_SHADERS}/BC6HEncode_EncodeBlockCS.inc")
  find_program(E999_FXC fxc.exe HINTS "C:/Program Files (x86)/Windows Kits/10/bin/${CMAKE_VS_WINDOWS_TARGET_PLATFORM_VERSION}/x64" "C:/Program Files (x86)/Windows Kits/10/bin/${CMAKE_SYSTEM_VERSION}.0/x64" "C:/Program Files (x86)/Windows Kits/10/bin/10.0.26100.0/x64")
  if(NOT E999_FXC)
    message(FATAL_ERROR "fxc.exe (Windows SDK) is required to build DirectXTex GPU BC7 encoders.")
  endif()
  file(MAKE_DIRECTORY "${E999_DIRECTXTEX_SHADERS}")
  file(TO_NATIVE_PATH "${E999_DIRECTXTEX_SHADER_SOURCE}/CompileShaders.cmd" e999_compile_script)
  file(TO_NATIVE_PATH "${E999_DIRECTXTEX_SHADERS}" e999_compile_output)
  file(TO_NATIVE_PATH "${E999_FXC}" e999_fxc_native)
  execute_process(COMMAND "${CMAKE_COMMAND}" -E env "CompileShadersOutput=${e999_compile_output}" "LegacyShaderCompiler=${e999_fxc_native}" cmd /c "${e999_compile_script}"
    WORKING_DIRECTORY "${E999_DIRECTXTEX_SHADER_SOURCE}" RESULT_VARIABLE e999_shader_result OUTPUT_VARIABLE e999_shader_log ERROR_VARIABLE e999_shader_log)
  if(NOT e999_shader_result EQUAL 0 OR NOT EXISTS "${E999_DIRECTXTEX_SHADERS}/BC6HEncode_EncodeBlockCS.inc")
    message(FATAL_ERROR "DirectXTex shader compilation failed:\n${e999_shader_log}")
  endif()
endif()
set(USE_PREBUILT_SHADERS ON CACHE BOOL "" FORCE)
set(COMPILED_SHADERS "${E999_DIRECTXTEX_SHADERS}" CACHE PATH "" FORCE)
add_subdirectory("${E999_DIRECTXTEX_ROOT}" "${CMAKE_BINARY_DIR}/deps/DirectXTex" EXCLUDE_FROM_ALL)

# OpenEXR reading (tinyexr 3.2.0 single header + bundled miniz), pinned by Tools/FetchGameLibraries.ps1.
enable_language(C)
# Ninja + MSVC take header dependencies from /showIncludes, whose prefix follows the compiler UI
# language. CMakePresets.json pins VSLANG=1033 (English); pin the matching prefix as well, because
# a build folder first configured in another language caches a prefix that no longer matches and
# Ninja then silently records no header dependencies (2026-10-17: 758 of 819 objects).
if(MSVC AND CMAKE_GENERATOR MATCHES "Ninja")
    foreach(e999_lang CXX C)
        set(CMAKE_${e999_lang}_CL_SHOWINCLUDES_PREFIX "Note: including file: ")
    endforeach()
    set(CMAKE_CL_SHOWINCLUDES_PREFIX "Note: including file: ")
endif()
set(E999_TINYEXR_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/out/deps/tinyexr-3.2.0/source/tinyexr-3.2.0")
if(NOT EXISTS "${E999_TINYEXR_ROOT}/tinyexr.h")
    message(FATAL_ERROR "tinyexr is required (EXR heightmaps / panoramas): run Tools/FetchGameLibraries.ps1")
endif()
add_library(E999Exr STATIC Engine/assets/ExrImage.cpp "${E999_TINYEXR_ROOT}/deps/miniz/miniz.c")
target_include_directories(E999Exr PRIVATE "${E999_TINYEXR_ROOT}" "${E999_TINYEXR_ROOT}/deps/miniz" PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_features(E999Exr PRIVATE cxx_std_17)
if(MSVC)
    set_source_files_properties("${E999_TINYEXR_ROOT}/deps/miniz/miniz.c" PROPERTIES COMPILE_OPTIONS "/w")
endif()

# Navigation meshes (Recast / Detour 1.6.0), pinned by Tools/FetchGameLibraries.ps1.
set(E999_RECAST_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/out/deps/recastnavigation-1.6.0/source/recastnavigation-1.6.0")
if(NOT EXISTS "${E999_RECAST_ROOT}/Recast/Include/Recast.h")
    message(FATAL_ERROR "Recast/Detour is required (navmesh): run Tools/FetchGameLibraries.ps1")
endif()
file(GLOB E999_RECAST_SOURCES "${E999_RECAST_ROOT}/Recast/Source/*.cpp" "${E999_RECAST_ROOT}/Detour/Source/*.cpp")
add_library(E999Recast STATIC ${E999_RECAST_SOURCES})
target_include_directories(E999Recast SYSTEM PUBLIC "${E999_RECAST_ROOT}/Recast/Include" "${E999_RECAST_ROOT}/Detour/Include")
if(MSVC)
    target_compile_options(E999Recast PRIVATE /w)
endif()

add_library(EngineRuntime STATIC
    Engine/assets/Skeleton.h
    Engine/assets/Skeleton.cpp
    Engine/gameplay/GameServices.h
    Engine/gameplay/GameAudio.cpp
    Engine/gameplay/GameNetwork.h
    Engine/gameplay/GameNetwork.cpp
    Engine/gameplay/GameUiRenderer.h
    Engine/gameplay/GameUiRenderer.cpp
    Engine/renderer/D3D12/D3D12FrameOverlay.h
    Engine/assets/HairCurves.cpp
    Engine/assets/HairCurves.h
    Engine/assets/E999File.cpp
    Engine/assets/E999File.h
    Engine/assets/Terrain.h
    Engine/assets/Terrain.cpp
    Engine/assets/MaterialGraph.cpp
    Engine/assets/HumanBody.cpp
    Engine/assets/HumanBody.h
    Engine/assets/BodyMesh.cpp
    Engine/assets/BodyMesh.h
    Engine/gameplay/OggVorbis.cpp
    Engine/gameplay/NavMesh.cpp
    Engine/assets/ModelLoader.h
    Engine/assets/ModelLoader.cpp
    Engine/core/Application.cpp
    Engine/core/Gamepad.h
    Engine/core/Gamepad.cpp
    Engine/core/Application.h Engine/core/ViewportOverlay.h
    Engine/core/EngineControls.h
    Engine/authoring/AuthoringSession.h
    Engine/authoring/AuthoredScene.h
    Engine/authoring/AuthoredScene.cpp
    Engine/authoring/AssetBounds.h
    Engine/authoring/AssetBounds.cpp
    Engine/physics/PhysicsWorld.h
    Engine/physics/PhysicsWorld.cpp
    Engine/physics/Cloth.cpp
    Engine/physics/ClothGpu.cpp
    Engine/physics/Fracture.cpp
    Engine/authoring/ProjectDocument.h
    Engine/authoring/ProjectDocument.cpp
    Engine/scripting/RubyRunner.h
    Engine/scripting/RubyRunner.cpp
    Engine/scripting/NativeModule.cpp
    Engine/core/DiscordPresence.h
    Engine/core/DiscordPresence.cpp
    Engine/core/FileSystem.cpp
    Engine/core/FileSystem.h
    Engine/core/Input.cpp
    Engine/core/Input.h
    Engine/core/Log.cpp
    Engine/core/CrashReport.cpp
    Engine/core/CrashReport.h
    Engine/core/Log.h
    Engine/core/Window.cpp
    Engine/core/Window.h
    Engine/core/Time.cpp
    Engine/core/Time.h
    Engine/renderer/D3D12/D3D12RaytracingScene.cpp
    Engine/renderer/D3D12/D3D12RaytracingScene.h
    Engine/renderer/D3D12/D3D12Dlss.cpp
    Engine/renderer/D3D12/D3D12Dlss.h
    Engine/renderer/D3D12/D3D12MegaGeometry.cpp
    Engine/renderer/D3D12/D3D12ClusterLod.h
    Engine/renderer/D3D12/D3D12ClusterLod.cpp
    Engine/renderer/D3D12/D3D12MegaGeometry.h
    Engine/renderer/D3D12/D3D12Nrd.cpp
    Engine/renderer/D3D12/D3D12Nrd.h
    Engine/renderer/D3D12/D3D12RtRenderer.cpp
    Engine/renderer/D3D12/D3D12LightBaker.cpp
    Engine/renderer/D3D12/D3D12RtRenderer.h
    Engine/renderer/D3D12/D3D12OcclusionCull.cpp
    Engine/renderer/D3D12/D3D12OcclusionCull.h
    Engine/renderer/D3D12/D3D12DisplayScaler.cpp
    Engine/renderer/D3D12/D3D12DisplayScaler.h
    Engine/renderer/D3D12/D3D12Device.cpp
    Engine/renderer/D3D12/D3D12Device.h
    Engine/renderer/D3D12/D3D12SwapChain.cpp
    Engine/renderer/D3D12/D3D12SwapChain.h
    Engine/renderer/D3D12/D3D12CommandContext.cpp
    Engine/renderer/D3D12/D3D12CommandContext.h
    Engine/renderer/D3D12/D3D12Buffer.cpp
    Engine/renderer/D3D12/D3D12Buffer.h
    Engine/renderer/D3D12/D3D12ReflectionProbe.cpp
    Engine/renderer/D3D12/D3D12FrameResources.cpp
    Engine/renderer/D3D12/D3D12Pipeline.cpp
    Engine/renderer/D3D12/D3D12RasterPrepare.cpp
    Engine/renderer/D3D12/D3D12RasterDraw.cpp
    Engine/renderer/D3D12/D3D12RasterShadows.cpp
    Engine/renderer/D3D12/D3D12RasterCamera.cpp
    Engine/renderer/D3D12/D3D12RasterPost.cpp
    Engine/renderer/D3D12/D3D12Pipeline.h
    Engine/renderer/raster/RasterRenderer.cpp
    Engine/renderer/raster/RasterRenderer.h
    Engine/renderer/raster/RasterShader.h
    Engine/renderer/D3D11/D3D11Device.cpp
    Engine/renderer/D3D11/D3D11Device.h
    Engine/renderer/D3D11/D3D11Pipeline.cpp
    Engine/renderer/D3D11/D3D11Pipeline.h
    Engine/renderer/D3D11/D3D11ReflectionProbe.cpp
    Engine/renderer/D3D11/D3D11SwapChain.cpp
    Engine/renderer/D3D11/D3D11SwapChain.h
    Engine/renderer/D3D11/D3D11DisplayScaler.cpp
    Engine/renderer/D3D11/D3D11DisplayScaler.h
    Engine/renderer/GraphicsDeviceFactory.cpp
    Engine/render2d/Sprite2D.cpp
    Engine/render2d/Tilemap.cpp
    Engine/render2d/Scene2D.cpp
    Engine/render2d/D3D11Renderer2D.cpp
    Engine/render2d/D3D12Renderer2D.cpp
    Engine/renderer/GraphicsDeviceFactory.h
    Engine/renderer/GraphicsDevice.h
    Engine/renderer/D3D12/RasterShader.h
    Engine/renderer/resources/CubeMesh.cpp
    Engine/renderer/resources/CubeMesh.h
    Engine/renderer/resources/HdrImage.h
    Engine/renderer/resources/HdrImage.cpp
    Engine/renderer/resources/EnvironmentMap.h
    Engine/renderer/resources/EnvironmentMap.cpp
    Engine/renderer/resources/LeafMesh.h
    Engine/renderer/resources/LeafMesh.cpp
    Engine/renderer/resources/SphereMesh.h
    Engine/renderer/resources/SphereMesh.cpp
    Engine/renderer/resources/Mesh.h
    Engine/renderer/resources/Mesh.cpp
    Engine/renderer/resources/Material.h
    Engine/renderer/resources/ImageData.h
    Engine/renderer/resources/ImageData.cpp
    Engine/renderer/resources/Texture.h
    Engine/renderer/resources/Texture.cpp
    Engine/renderer/resources/TextureCooking.h
    Engine/renderer/resources/TextureCooking.cpp
    Engine/renderer/resources/TextureStreamer.h
    Engine/renderer/resources/TextureStreamer.cpp
    Engine/renderer/resources/ParticleMesh.h
    Engine/renderer/resources/ParticleMesh.cpp
    Engine/world/Particles.h
    Engine/renderer/D3D12/D3D12UploadQueue.h
    Engine/renderer/D3D12/D3D12UploadQueue.cpp
    Engine/world/Transform.h
    Engine/world/Transform.cpp
    Engine/renderer/scene/Light.h
    Engine/world/Scene.h
    Engine/world/Scene.cpp
    Engine/renderer/scene/GalleryScene.cpp
    Engine/renderer/scene/GalleryScene.h
    Engine/renderer/scene/Camera.cpp
    Engine/renderer/scene/Atmosphere.h
    Engine/renderer/scene/Atmosphere.cpp
    Engine/renderer/scene/SkyImage.cpp
    Engine/renderer/scene/BakedLighting.cpp
    Engine/renderer/scene/Camera.h
    Engine/renderer/scene/Visibility.h
)

add_executable(Engine Engine/core/Engine.cpp)
target_link_libraries(EngineRuntime PUBLIC xaudio2 user32 gdi32 d3d12 d3d11 dxgi d3dcompiler windowscodecs ole32 dbghelp dxguid)
# Experimental RTX Neural Shading model loader (RTXNS FP16 Disney network) for the RT renderer.
target_sources(EngineRuntime PRIVATE Engine/assets/NeuralBrdfAsset.h Engine/assets/NeuralBrdfAsset.cpp)
target_link_libraries(EngineRuntime PRIVATE DirectXTex d3d11)
# Attribute-aware cluster hierarchy baking and deterministic screen-error cuts (RT cluster LOD, C-8).
set(E999_MESHOPT_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/out/deps/meshoptimizer-1.1/source/meshoptimizer-1.1")
set(E999_CLUSTER_LOD_HEADERS "${CMAKE_CURRENT_SOURCE_DIR}/out/deps/RTXMG-2.1.0/rtxmg/cluster_lod/baking")
if(NOT EXISTS "${E999_MESHOPT_ROOT}/src/meshoptimizer.h" OR NOT EXISTS "${E999_CLUSTER_LOD_HEADERS}/meshopt_clusterlod.h")
 message(FATAL_ERROR "meshoptimizer 1.1 and RTXMG cluster_lod headers are required (out/deps).")
endif()
file(GLOB cluster_meshopt_sources CONFIGURE_DEPENDS "${E999_MESHOPT_ROOT}/src/*.cpp")
add_library(RtClusterBaker STATIC Engine/assets/ClusterLod.cpp Engine/assets/AutoLod.cpp ${cluster_meshopt_sources})
target_compile_features(RtClusterBaker PUBLIC cxx_std_17)
target_include_directories(RtClusterBaker PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}" PRIVATE "${E999_MESHOPT_ROOT}/src" "${E999_CLUSTER_LOD_HEADERS}")
# Project collaboration (server + sync client); no engine dependencies so the server stays small.
add_library(Collab STATIC Engine/collab/CollabProtocol.cpp Engine/collab/CollabProtocol.h Engine/collab/CollabServer.cpp Engine/collab/CollabServer.h Engine/collab/CollabClient.cpp Engine/collab/CollabClient.h)
target_compile_features(Collab PUBLIC cxx_std_17)
target_include_directories(Collab PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_options(Collab PRIVATE /utf-8)
target_link_libraries(Collab PUBLIC ws2_32 bcrypt)
add_executable(Engine999Server Tools/collab/ServerMain.cpp)
target_link_libraries(Engine999Server PRIVATE Collab)
target_compile_options(Engine999Server PRIVATE /utf-8)
target_link_libraries(EngineRuntime PUBLIC xinput mfplat mfreadwrite mfuuid ws2_32 d3d11 d2d1 dwrite RtClusterBaker E999Exr E999Recast)
target_link_libraries(EngineRuntime PUBLIC PhysX PhysXCommon PhysXFoundation PhysXExtensions PhysXCooking PhysXPvdSDK)
target_include_directories(EngineRuntime SYSTEM PRIVATE "${E999_PHYSX_ROOT}/include")
target_include_directories(EngineRuntime SYSTEM PRIVATE ${CUDAToolkit_INCLUDE_DIRS})
add_custom_target(PhysXGpuRuntime ALL
 COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:PhysXGpu>" "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/PhysXGpu.dll" VERBATIM)
add_dependencies(PhysXGpuRuntime PhysXGpu)
add_dependencies(EngineRuntime PhysXGpuRuntime)
target_compile_definitions(EngineRuntime PRIVATE PX_PHYSX_STATIC_LIB)
# Benchmark/test targets also compile EngineRuntime sources directly.
link_libraries(xaudio2 PhysX PhysXCommon PhysXFoundation PhysXExtensions PhysXCooking PhysXPvdSDK)
include_directories(SYSTEM "${E999_PHYSX_ROOT}/include")
include_directories(SYSTEM ${CUDAToolkit_INCLUDE_DIRS})
add_compile_definitions(PX_PHYSX_STATIC_LIB)
target_link_libraries(Engine PRIVATE EngineRuntime)
option(E999_EDITOR_QT "Build the Qt Widgets editor" ON)
if(E999_EDITOR_QT)
    # Install with Tools/InstallQt.ps1, or provide a Qt SDK through CMAKE_PREFIX_PATH.
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/out/deps/Qt/6.8.3/msvc2022_64/lib/cmake/Qt6/Qt6Config.cmake")
        list(APPEND CMAKE_PREFIX_PATH "${CMAKE_CURRENT_SOURCE_DIR}/out/deps/Qt/6.8.3/msvc2022_64")
    endif()
    find_package(Qt6 6.8 REQUIRED COMPONENTS Widgets Network)
    add_executable(Editor Editor/qt/scene/ScenePick.cpp Editor/qt/scene/ScenePick.h Editor/qt/tools/CommandPalette.cpp Editor/qt/tools/CommandPalette.h Editor/qt/tools/SequenceEditor.cpp Editor/qt/tools/SequenceEditor.h Editor/qt/tools/VfxEditor.cpp Editor/qt/tools/VfxEditor.h Editor/qt/assets/AssetsWindow.cpp Editor/qt/assets/BuiltInAssets.cpp Editor/qt/assets/AssetsWindow.h Editor/qt/project/ProjectShare.cpp Editor/qt/project/ProjectShare.h Editor/qt/project/ProjectCreation.cpp Editor/qt/project/ProjectCreation.h Editor/qt/project/ProjectHub.cpp Editor/qt/project/ProjectHub.h Editor/qt/ui/LineIcons.cpp Editor/qt/ui/LineIcons.h Editor/qt/storage/StudioLog.cpp Editor/qt/storage/StudioLog.h Editor/qt/code/VsCode.cpp Editor/qt/code/VsCode.h Editor/qt/code/DapServer.cpp Editor/qt/code/DapServer.h Editor/qt/tools/GraphicsDock.cpp Editor/qt/tools/GraphicsScriptBody.cpp Editor/qt/tools/GraphicsDock.h Editor/qt/tools/DlssDock.cpp Editor/qt/tools/DlssDock.h Editor/qt/tools/ProductionTools.cpp Editor/qt/tools/ProductionTools.h Editor/qt/tools/AnimationDocument.h Editor/qt/QtMain.cpp Editor/qt/QtStudioApplication.cpp Editor/qt/QtStudioApplication.h Editor/qt/storage/SaveService.cpp Editor/qt/storage/SaveService.h Editor/qt/export/ExportService.cpp Editor/qt/scene/SceneTools.cpp Editor/qt/material/MaterialGraphEditor.cpp Editor/qt/character/CharacterCreator.cpp Editor/qt/scene/SceneTools.h Editor/qt/assets/AssetService.cpp Editor/qt/assets/AssetService.h Tools/packaging/GamePackage.cpp Editor/qt/StudioWindow.ui)
    add_library(CinemaTools STATIC Editor/qt/tools/Cinema.cpp Editor/qt/tools/CinemaMedia.cpp)
    target_compile_features(CinemaTools PRIVATE cxx_std_17)
    target_compile_options(CinemaTools PRIVATE /utf-8)
    target_compile_definitions(CinemaTools PRIVATE NOMINMAX QT_NO_KEYWORDS)
    target_link_libraries(CinemaTools PUBLIC Qt6::Widgets PRIVATE mfplat mfreadwrite mfuuid ole32)
    target_link_libraries(Editor PRIVATE CinemaTools)
    set_target_properties(Editor PROPERTIES AUTOMOC ON AUTOUIC ON WIN32_EXECUTABLE ON)
 # GUI program (no console window); main() stays the entry. Output goes to the session log (StudioLog).
 target_link_options(Editor PRIVATE /ENTRY:mainCRTStartup)
    target_link_libraries(Editor PRIVATE EngineRuntime E999Conversion Qt6::Widgets Qt6::GuiPrivate Qt6::Network shell32 bcrypt cabinet)
    target_compile_definitions(Editor PRIVATE QT_NO_KEYWORDS)
    get_target_property(qt_qmake Qt6::qmake IMPORTED_LOCATION)
    get_filename_component(qt_bin "${qt_qmake}" DIRECTORY)
    find_program(E999_WINDEPLOYQT windeployqt HINTS "${qt_bin}" REQUIRED)
    add_custom_command(TARGET Editor POST_BUILD
        COMMAND "${E999_WINDEPLOYQT}" "$<IF:$<CONFIG:Debug>,--debug,--release>" --no-translations --no-compiler-runtime --no-opengl-sw "$<TARGET_FILE:Editor>"
        VERBATIM)
    # Scripts are edited in VS Code: Tools/vscode/engine999 (plain JS, no npm) is zipped into
    # bin/Tools/vscode/engine999.vsix, which the editor installs with `code --install-extension`.
    set(e999_vsix_stage "${CMAKE_BINARY_DIR}/vscode-vsix")
    set(e999_vsix "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/Tools/vscode/engine999.vsix")
    file(GLOB e999_vsix_sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/Tools/vscode/engine999/*" "${CMAKE_CURRENT_SOURCE_DIR}/Tools/vscode/package/*")
    add_custom_command(OUTPUT "${e999_vsix}"
        COMMAND ${CMAKE_COMMAND} -E rm -rf "${e999_vsix_stage}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${e999_vsix_stage}/extension" "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/Tools/vscode"
        COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/Tools/vscode/engine999" "${e999_vsix_stage}/extension"
        COMMAND ${CMAKE_COMMAND} -E copy "${CMAKE_CURRENT_SOURCE_DIR}/Tools/vscode/package/extension.vsixmanifest" "${CMAKE_CURRENT_SOURCE_DIR}/Tools/vscode/package/[Content_Types].xml" "${e999_vsix_stage}"
        COMMAND ${CMAKE_COMMAND} -E chdir "${e999_vsix_stage}" ${CMAKE_COMMAND} -E tar cf "${e999_vsix}" --format=zip extension.vsixmanifest "[Content_Types].xml" extension
        DEPENDS ${e999_vsix_sources}
        VERBATIM)
    add_custom_target(Engine999VsCode DEPENDS "${e999_vsix}")
    add_dependencies(Editor Engine999VsCode)
    if(MSVC AND CMAKE_GENERATOR MATCHES "Ninja")
        set_property(SOURCE Editor/qt/QtMain.cpp Editor/qt/QtStudioApplication.cpp Editor/qt/scene/SceneTools.cpp Editor/qt/assets/AssetService.cpp APPEND PROPERTY OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/Editor/qt/QtStudioApplication.h;${CMAKE_CURRENT_SOURCE_DIR}/Editor/qt/StudioWindow.ui;${CMAKE_CURRENT_SOURCE_DIR}/Editor/qt/storage/SaveService.h;${CMAKE_CURRENT_SOURCE_DIR}/Editor/qt/scene/SceneTools.h;${CMAKE_CURRENT_SOURCE_DIR}/Editor/qt/assets/AssetService.h")
    endif()
else()
    add_executable(Editor Editor/main.cpp Editor/EditorApplication.cpp Editor/EditorApplication.h Editor/StudioApplication.cpp Editor/StudioApplication.h Editor/project/ProjectDocument.h Editor/scripting/RubyRunner.h)
    target_link_libraries(Editor PRIVATE EngineRuntime comctl32 comdlg32 shell32)
endif()

# MSVC/Ninja may miss localized /showIncludes output. Explicitly track
# registered project headers so class layout changes rebuild all consumers.
if(MSVC AND CMAKE_GENERATOR MATCHES "Ninja")
    target_sources(EngineRuntime PRIVATE Engine/authoring/Hierarchy.h)
    get_target_property(engine_sources EngineRuntime SOURCES)
    set(engine_headers)
    foreach(source IN LISTS engine_sources)
        if(source MATCHES "\\.(h|hpp)$")
            get_filename_component(header_path "${source}" ABSOLUTE
                BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
            list(APPEND engine_headers "${header_path}")
        endif()
    endforeach()
    foreach(source IN LISTS engine_sources)
        if(source MATCHES "\\.cpp$")
            set_property(SOURCE "${source}" APPEND PROPERTY
                OBJECT_DEPENDS "${engine_headers}")
        endif()
    endforeach()
    set_property(SOURCE Engine/core/Engine.cpp Editor/main.cpp Editor/EditorApplication.cpp Editor/StudioApplication.cpp Editor/qt/QtMain.cpp Editor/qt/QtStudioApplication.cpp APPEND PROPERTY OBJECT_DEPENDS "${engine_headers};${CMAKE_CURRENT_SOURCE_DIR}/Editor/EditorApplication.h;${CMAKE_CURRENT_SOURCE_DIR}/Editor/StudioApplication.h;${CMAKE_CURRENT_SOURCE_DIR}/Editor/project/ProjectDocument.h;${CMAKE_CURRENT_SOURCE_DIR}/Editor/scripting/RubyRunner.h")
    get_target_property(studio_sources Editor SOURCES)
    foreach(source IN LISTS studio_sources)
        if(source MATCHES "\\.cpp$")
            set_property(SOURCE "${source}" APPEND PROPERTY OBJECT_DEPENDS "${engine_headers};${CMAKE_CURRENT_SOURCE_DIR}/Editor/qt/scene/ViewportGizmo.h")
        endif()
    endforeach()
endif()
target_compile_definitions(EngineRuntime PUBLIC UNICODE _UNICODE)

target_compile_features(EngineRuntime PUBLIC cxx_std_17)
set_target_properties(EngineRuntime PROPERTIES CXX_EXTENSIONS OFF)
target_include_directories(EngineRuntime PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}" PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/out/deps/Streamline-2.14.1/include")
# Game-system libraries pinned by Tools/FetchGameLibraries.ps1.
set(E999_STB_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/out/deps/stb-2c980bb5/source/stb-2c980bb59875b0d32144a71867fbdebb2f77cd20")
if(NOT EXISTS "${E999_STB_ROOT}/stb_vorbis.c")
    message(FATAL_ERROR "stb_vorbis is required (OGG audio): run Tools/FetchGameLibraries.ps1")
endif()
set_source_files_properties(Engine/gameplay/OggVorbis.cpp PROPERTIES INCLUDE_DIRECTORIES "${E999_STB_ROOT}")
target_link_libraries(EngineRuntime PUBLIC wintrust)

if(MSVC)
    target_compile_options(EngineRuntime PUBLIC /W4 /permissive- /utf-8)
else()
    target_compile_options(EngineRuntime PUBLIC -Wall -Wextra -Wpedantic)
endif()

add_custom_target(CubeShader ALL
    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:Engine>/Shaders"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/Shaders/raster/Cube.hlsl"
        "$<TARGET_FILE_DIR:Engine>/Shaders/Cube.hlsl"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/Shaders/raster/PostProcess.hlsl"
        "$<TARGET_FILE_DIR:Engine>/Shaders/PostProcess.hlsl"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/Shaders/raster/Display.hlsl" "$<TARGET_FILE_DIR:Engine>/Shaders/Display.hlsl"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/Shaders/raster/Sprite2D.hlsl" "$<TARGET_FILE_DIR:Engine>/Shaders/Sprite2D.hlsl"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/Shaders/raster/Occlusion.hlsl" "$<TARGET_FILE_DIR:Engine>/Shaders/Occlusion.hlsl"
    VERBATIM
)
add_dependencies(Engine CubeShader)
add_dependencies(Editor CubeShader)

# DXR 1.1 shaders are separate from the established SM5.1 raster shaders.
file(GLOB dxr_compilers "C:/Program Files (x86)/Windows Kits/10/bin/*/x64/dxc.exe")
list(SORT dxr_compilers COMPARE NATURAL ORDER DESCENDING)
find_program(E999_DXC NAMES dxc HINTS ${dxr_compilers})
if(NOT E999_DXC AND dxr_compilers)
    list(GET dxr_compilers 0 E999_DXC)
endif()
if(E999_DXC)
    foreach(rt_material_file
        "RTXCR-Material-Library-eb184f96/shaders/include/rtxcr/HairFarFieldBCSDF.hlsli"
        "RTXCR-Geometry-Library-d6886b9f/include/CurveTessellation.h"
        "RTXTF-Library-771b42b2/STFSamplerState.hlsli")
        if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/out/deps/${rt_material_file}")
            message(FATAL_ERROR "RT material SDK missing. Run Tools/FetchRTMaterials.ps1.")
        endif()
    endforeach()
    set(E999_RTXDI_INCLUDE "${CMAKE_CURRENT_SOURCE_DIR}/out/deps/RTXDI-3.1.0/Libraries/Rtxdi/Include")
    if(NOT EXISTS "${E999_RTXDI_INCLUDE}/Rtxdi/DI/Reservoir.hlsli")
        message(FATAL_ERROR "RTXDI 3.1.0 is missing. Run powershell -File Tools/FetchRTXDI.ps1 first.")
    endif()
    # Each DXR variant is its own build output. POST_BUILD commands recompiled
    # every variant serially on every build (~25 min); outputs with DEPENDS
    # skip unchanged shaders and let Ninja compile variants in parallel.
    # SDK shader headers live in version/commit-named out/deps folders; a new
    # SDK changes the include paths, so Ninja's command tracking rebuilds.
    file(GLOB_RECURSE E999_DXR_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/Shaders/RayTracing/*.hlsl" "${CMAKE_CURRENT_SOURCE_DIR}/Shaders/RayTracing/*.hlsli" "${CMAKE_CURRENT_SOURCE_DIR}/Shaders/common/*.hlsli")
    list(APPEND E999_DXR_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/Engine/renderer/D3D12/RtSceneLimits.h" "${CMAKE_CURRENT_SOURCE_DIR}/Engine/fluid/shaders/FluidFire.hlsli")
    set_property(GLOBAL APPEND PROPERTY JOB_POOLS dxr=12)
    # Arguments are the DXC command line; -Fo names the file placed in bin/Shaders.
    function(e999_dxr_shader)
        set(arguments ${ARGN})
        list(FIND arguments "-Fo" fo)
        math(EXPR fo_value "${fo}+1")
        list(GET arguments ${fo_value} requested)
        list(REMOVE_AT arguments ${fo} ${fo_value})
        get_filename_component(name "${requested}" NAME)
        set(output "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/Shaders/${name}")
        add_custom_command(OUTPUT "${output}"
            COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/Shaders"
            COMMAND "${E999_DXC}" ${arguments} -Fo "${output}"
            DEPENDS ${E999_DXR_SOURCES}
            COMMENT "DXC ${name}"
            JOB_POOL dxr
            VERBATIM)
        set_property(GLOBAL APPEND PROPERTY E999_DXR_OUTPUTS "${output}")
    endfunction()
    add_custom_target(DxrShaders ALL
        COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:Engine>/Shaders"
        VERBATIM)
    e999_dxr_shader(-I "${E999_NTC_HEADERS}" -I "${E999_RTXDI_INCLUDE}" -I "${CMAKE_CURRENT_SOURCE_DIR}/out/deps/NRD-4.17.3/Shaders" -nologo -T cs_6_5 -E Main -O3
        "${CMAKE_CURRENT_SOURCE_DIR}/Shaders/RayTracing/PureRt.hlsl"
        -Fo "$<TARGET_FILE_DIR:Engine>/Shaders/PureRt.cso")
    e999_dxr_shader(-I "${E999_NTC_HEADERS}" -I "${E999_RTXDI_INCLUDE}" -I "${CMAKE_CURRENT_SOURCE_DIR}/out/deps/NRD-4.17.3/Shaders" -nologo -T cs_6_5 -E ToneMain "${CMAKE_CURRENT_SOURCE_DIR}/Shaders/RayTracing/PureRt.hlsl" -Fo "$<TARGET_FILE_DIR:Engine>/Shaders/PureRtTone.cso")
    e999_dxr_shader(-I "${E999_NTC_HEADERS}" -I "${E999_RTXDI_INCLUDE}" -I "${CMAKE_CURRENT_SOURCE_DIR}/out/deps/NRD-4.17.3/Shaders" -nologo -T cs_6_5 -E ExposureMain "${CMAKE_CURRENT_SOURCE_DIR}/Shaders/RayTracing/PureRt.hlsl" -Fo "$<TARGET_FILE_DIR:Engine>/Shaders/PureRtExposure.cso")
    e999_dxr_shader(-I "${E999_NTC_HEADERS}" -I "${E999_RTXDI_INCLUDE}" -I "${CMAKE_CURRENT_SOURCE_DIR}/out/deps/NRD-4.17.3/Shaders" -nologo -T cs_6_5 -E EmissiveCacheMain "${CMAKE_CURRENT_SOURCE_DIR}/Shaders/RayTracing/PureRt.hlsl" -Fo "$<TARGET_FILE_DIR:Engine>/Shaders/PureRtEmissiveCache.cso")
    e999_dxr_shader(-I "${E999_NTC_HEADERS}" -I "${E999_RTXDI_INCLUDE}" -I "${CMAKE_CURRENT_SOURCE_DIR}/out/deps/NRD-4.17.3/Shaders" -nologo -T cs_6_5 -E LightGridMain "${CMAKE_CURRENT_SOURCE_DIR}/Shaders/RayTracing/PureRt.hlsl" -Fo "$<TARGET_FILE_DIR:Engine>/Shaders/PureRtLightGrid.cso")
    e999_dxr_shader(-I "${E999_NTC_HEADERS}" -I "${E999_RTXDI_INCLUDE}" -I "${CMAKE_CURRENT_SOURCE_DIR}/out/deps/NRD-4.17.3/Shaders" -nologo -T cs_6_5 -E ToonOutlineMain "${CMAKE_CURRENT_SOURCE_DIR}/Shaders/RayTracing/PureRt.hlsl" -Fo "$<TARGET_FILE_DIR:Engine>/Shaders/PureRtToonOutline.cso")
    # GPU cloth solver (Engine/physics/ClothGpu.cpp); built with the DXR shaders for DXC, not a ray tracing shader.
    e999_dxr_shader(-nologo -T cs_6_0 -E ClothMain "${CMAKE_CURRENT_SOURCE_DIR}/Shaders/RayTracing/ClothCompute.hlsl" -Fo "$<TARGET_FILE_DIR:Engine>/Shaders/ClothCompute.cso")
    e999_dxr_shader(-I "${E999_NTC_HEADERS}" -I "${E999_RTXDI_INCLUDE}" -I "${CMAKE_CURRENT_SOURCE_DIR}/out/deps/NRD-4.17.3/Shaders" -nologo -T cs_6_5 -E DenoiseMain "${CMAKE_CURRENT_SOURCE_DIR}/Shaders/RayTracing/PureRt.hlsl" -Fo "$<TARGET_FILE_DIR:Engine>/Shaders/PureRtDenoise.cso")
    e999_dxr_shader(-I "${E999_NTC_HEADERS}" -I "${E999_RTXDI_INCLUDE}" -I "${CMAKE_CURRENT_SOURCE_DIR}/out/deps/NRD-4.17.3/Shaders" -nologo -T cs_6_5 -E BloomMain "${CMAKE_CURRENT_SOURCE_DIR}/Shaders/RayTracing/PureRt.hlsl" -Fo "$<TARGET_FILE_DIR:Engine>/Shaders/PureRtBloom.cso")
    e999_dxr_shader(-nologo -T cs_6_5 -E Main "${CMAKE_CURRENT_SOURCE_DIR}/Shaders/RayTracing/RtSkin.hlsl" -Fo "$<TARGET_FILE_DIR:Engine>/Shaders/RtSkin.cso")
    e999_dxr_shader(-nologo -T cs_6_5 -E Main "${CMAKE_CURRENT_SOURCE_DIR}/Shaders/RayTracing/RtParticles.hlsl" -Fo "$<TARGET_FILE_DIR:Engine>/Shaders/RtParticles.cso")
    e999_dxr_shader(-nologo -T cs_6_5 -E Main "${CMAKE_CURRENT_SOURCE_DIR}/Shaders/RayTracing/RtHistoryProbe.hlsl" -Fo "$<TARGET_FILE_DIR:Engine>/Shaders/RtHistoryProbe.cso")
    e999_dxr_shader(-I "${E999_NTC_HEADERS}" -I "${E999_RTXDI_INCLUDE}" -I "${CMAKE_CURRENT_SOURCE_DIR}/out/deps/NRD-4.17.3/Shaders" -nologo -T cs_6_5 -E NrdCompositeMain "${CMAKE_CURRENT_SOURCE_DIR}/Shaders/RayTracing/PureRt.hlsl" -Fo "$<TARGET_FILE_DIR:Engine>/Shaders/PureRtNrdComposite.cso")
    e999_dxr_shader(-I "${E999_NTC_HEADERS}" -I "${E999_RTXDI_INCLUDE}" -I "${CMAKE_CURRENT_SOURCE_DIR}/out/deps/NRD-4.17.3/Shaders" -nologo -T cs_6_5 -E DiTemporalMain "${CMAKE_CURRENT_SOURCE_DIR}/Shaders/RayTracing/PureRt.hlsl" -Fo "$<TARGET_FILE_DIR:Engine>/Shaders/PureRtDiTemporal.cso")
    e999_dxr_shader(-I "${E999_NTC_HEADERS}" -I "${E999_RTXDI_INCLUDE}" -I "${CMAKE_CURRENT_SOURCE_DIR}/out/deps/NRD-4.17.3/Shaders" -nologo -T cs_6_5 -E DiAtrousMain "${CMAKE_CURRENT_SOURCE_DIR}/Shaders/RayTracing/PureRt.hlsl" -Fo "$<TARGET_FILE_DIR:Engine>/Shaders/PureRtDiAtrous.cso")
    # NTC inference is compiled only into this base-path variant; its PSO is
    # created lazily when graphics.rt.ntc is enabled.
    e999_dxr_shader(-I "${E999_NTC_HEADERS}" -I "${E999_RTXDI_INCLUDE}" -I "${CMAKE_CURRENT_SOURCE_DIR}/out/deps/NRD-4.17.3/Shaders" -D E999_NTC_SHADER=1 -nologo -T cs_6_5 -E Main -O3 "${CMAKE_CURRENT_SOURCE_DIR}/Shaders/RayTracing/PureRt.hlsl" -Fo "$<TARGET_FILE_DIR:Engine>/Shaders/PureRtNtc.cso")
    # Clear coat / sheen base path (C-4); its PSO is created when a prepared scene has such materials.
    e999_dxr_shader(-I "${E999_NTC_HEADERS}" -I "${E999_RTXDI_INCLUDE}" -I "${CMAKE_CURRENT_SOURCE_DIR}/out/deps/NRD-4.17.3/Shaders" -D E999_LOBES_SHADER=1 -nologo -T cs_6_5 -E Main -O3 "${CMAKE_CURRENT_SOURCE_DIR}/Shaders/RayTracing/PureRt.hlsl" -Fo "$<TARGET_FILE_DIR:Engine>/Shaders/PureRtLobes.cso")
    # Experimental RTX Neural Shading variant (RtNeural.hlsli): preview DXC 1.10 / SM 6.10 linear
    # algebra, run on the Agility 1.721.3-preview runtime copied to bin/D3D12Preview. Built only when
    # Tools/FetchNeuralToolchain.ps1 and Tools/FetchRTXNS.ps1 provided the pinned toolchain and model.
    set(E999_NEURAL_DXC "${CMAKE_CURRENT_SOURCE_DIR}/out/deps/DXC-1.10.2605.24/sdk/bin/x64/dxc.exe")
    set(E999_AGILITY_PREVIEW "${CMAKE_CURRENT_SOURCE_DIR}/out/deps/Agility-1.721.3-preview/sdk/build/native/bin/x64")
    set(E999_NEURAL_MODEL "${CMAKE_CURRENT_SOURCE_DIR}/out/deps/RTXNS-1.5.0/assets/data/disney.ns.bin")
    if(EXISTS "${E999_NEURAL_DXC}" AND EXISTS "${E999_AGILITY_PREVIEW}/D3D12Core.dll" AND EXISTS "${E999_NEURAL_MODEL}")
        set(e999_neural_output "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/Shaders/PureRtNeural.cso")
        add_custom_command(OUTPUT "${e999_neural_output}"
            COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/Shaders"
            COMMAND "${E999_NEURAL_DXC}" -I "${E999_NTC_HEADERS}" -I "${E999_RTXDI_INCLUDE}" -I "${CMAKE_CURRENT_SOURCE_DIR}/out/deps/NRD-4.17.3/Shaders"
                -I "${CMAKE_CURRENT_SOURCE_DIR}/out/deps/DXC-1.10.2605.24/sdk/inc/hlsl" -D E999_NEURAL_SHADER=1 -nologo -T cs_6_10 -E Main -O3 -enable-16bit-types
                "${CMAKE_CURRENT_SOURCE_DIR}/Shaders/RayTracing/PureRt.hlsl" -Fo "${e999_neural_output}"
            DEPENDS ${E999_DXR_SOURCES}
            COMMENT "DXC (preview) PureRtNeural.cso"
            JOB_POOL dxr
            VERBATIM)
        set_property(GLOBAL APPEND PROPERTY E999_DXR_OUTPUTS "${e999_neural_output}")
        add_custom_target(NeuralShadingRuntime ALL
            COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/D3D12Preview" "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/Assets/Neural"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${E999_AGILITY_PREVIEW}/D3D12Core.dll" "${E999_AGILITY_PREVIEW}/d3d12SDKLayers.dll" "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/D3D12Preview"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${E999_NEURAL_MODEL}" "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/Assets/Neural/disney.ns.bin"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/out/deps/Agility-1.721.3-preview/sdk/LICENSE.txt" "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/D3D12Preview/agility-preview.license.txt"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/out/deps/RTXNS-1.5.0/LICENSE.MD" "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/Assets/Neural/rtxns.license.txt"
            VERBATIM)
        add_dependencies(DxrShaders NeuralShadingRuntime)
    endif()
    add_dependencies(Engine DxrShaders)
else()
    message(WARNING "DXC unavailable: DXR shader is not built; raster remains available")
endif()
include(cmake/Flow.cmake)

configure_file(Tools/packaging/Version.rc.in "${CMAKE_CURRENT_BINARY_DIR}/Version.rc" @ONLY)
target_sources(Engine PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/Version.rc")
target_sources(Editor PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/Version.rc")
add_executable(HairConverter Tools/HairConverter.cpp)
target_link_libraries(HairConverter PRIVATE EngineRuntime)
target_include_directories(HairConverter PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_features(HairConverter PRIVATE cxx_std_17)
target_compile_options(HairConverter PRIVATE /utf-8)
target_sources(HairConverter PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/Version.rc")
set_property(SOURCE Tools/HairConverter.cpp APPEND PROPERTY OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/Engine/assets/E999File.h;${CMAKE_CURRENT_SOURCE_DIR}/out/deps/RTXCR-Geometry-Library-d6886b9f/include/CurveTessellation.h")
add_dependencies(Editor HairConverter)
if(BUILD_TESTING)
 add_executable(HairCurvesTests Tests/HairCurvesTests.cpp)
 target_link_libraries(HairCurvesTests PRIVATE EngineRuntime)
 add_test(NAME HairCurvesTests COMMAND HairCurvesTests)
 set_property(SOURCE Tests/HairCurvesTests.cpp APPEND PROPERTY OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/Engine/assets/HairCurves.h;${CMAKE_CURRENT_SOURCE_DIR}/Engine/assets/E999File.h")
endif()
if(TARGET DxrShaders)
    foreach(rt_license "RTXCR-Material-Library-eb184f96/License.txt" "RTXCR-Geometry-Library-d6886b9f/License.txt" "RTXTF-Library-771b42b2/LICENSE.txt")
        get_filename_component(rt_library "${rt_license}" DIRECTORY)
        add_custom_command(TARGET DxrShaders POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/out/deps/${rt_license}" "$<TARGET_FILE_DIR:Engine>/Shaders/${rt_library}.license.txt")
    endforeach()
endif()

add_custom_target(TextureAssets ALL
    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:Engine>/Assets/Textures"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/Assets/Textures/Checker.png"
        "$<TARGET_FILE_DIR:Engine>/Assets/Textures/Checker.png"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/Assets/Textures/RippleNormal.png"
        "${CMAKE_CURRENT_SOURCE_DIR}/Assets/Textures/Roughness.png"
        "${CMAKE_CURRENT_SOURCE_DIR}/Assets/Textures/Metallic.png"
        "${CMAKE_CURRENT_SOURCE_DIR}/Assets/Textures/Leaf.png"
        "$<TARGET_FILE_DIR:Engine>/Assets/Textures"
    VERBATIM
)
add_dependencies(Engine TextureAssets)
add_custom_target(EnvironmentAssets ALL
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_CURRENT_SOURCE_DIR}/Assets/Environments"
        "$<TARGET_FILE_DIR:Engine>/Assets/Environments"
    VERBATIM
)
add_dependencies(Engine EnvironmentAssets)

include(CTest)
set(E999_NTC_HEADERS "${CMAKE_CURRENT_SOURCE_DIR}/out/deps/RTXNTC-0.10.0/source/RTXNTC-Library-35ec039503ef5e151c661beccc82390948dd5218/include")
option(E999_BUILD_RENDER_BENCHMARK "Build uncapped gallery benchmark and capture tool" OFF)
if(E999_BUILD_RENDER_BENCHMARK)
    # Link the engine library instead of recompiling its ~47 sources per tool.
    add_executable(RenderBenchmark Tools/RenderBenchmark.cpp)
    target_link_libraries(RenderBenchmark PRIVATE EngineRuntime)
    target_include_directories(RenderBenchmark PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_compile_features(RenderBenchmark PRIVATE cxx_std_17)
    target_compile_definitions(RenderBenchmark PRIVATE UNICODE _UNICODE)
    target_link_libraries(RenderBenchmark PRIVATE user32 gdi32 d3d12 dxgi d3dcompiler windowscodecs ole32 psapi)
    if(MSVC)
        target_compile_options(RenderBenchmark PRIVATE /W4 /permissive- /utf-8)
        set_property(SOURCE Tools/RenderBenchmark.cpp APPEND PROPERTY OBJECT_DEPENDS "${engine_headers}")
    endif()
    add_dependencies(RenderBenchmark CubeShader TextureAssets EnvironmentAssets)
    add_executable(RtBenchmark Tools/RtBenchmark.cpp)
    target_link_libraries(RtBenchmark PRIVATE EngineRuntime)
    target_include_directories(RtBenchmark PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_compile_features(RtBenchmark PRIVATE cxx_std_17)
    target_compile_definitions(RtBenchmark PRIVATE UNICODE _UNICODE)
    target_link_libraries(RtBenchmark PRIVATE user32 gdi32 d3d12 dxgi d3dcompiler windowscodecs ole32 psapi)
    if(MSVC)
        target_compile_options(RtBenchmark PRIVATE /W4 /permissive- /utf-8)
        set_property(SOURCE Tools/RtBenchmark.cpp APPEND PROPERTY OBJECT_DEPENDS "${engine_headers}")
    endif()
    add_dependencies(RtBenchmark TextureAssets EnvironmentAssets)
    if(TARGET DxrShaders)
        add_dependencies(RenderBenchmark DxrShaders)
        add_dependencies(RtBenchmark DxrShaders)
    endif()
endif()
option(E999_BUILD_GPU_TESTS "Build D3D12 resize/frame-lifetime regression test (requires a GPU)" OFF)
if(BUILD_TESTING AND E999_BUILD_GPU_TESTS)
    add_executable(RenderLifecycleTests Tests/RenderLifecycleTests.cpp)
    target_link_libraries(RenderLifecycleTests PRIVATE EngineRuntime)
    target_include_directories(RenderLifecycleTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/out/deps/Streamline-2.14.1/include")
    target_compile_features(RenderLifecycleTests PRIVATE cxx_std_17)
    target_compile_definitions(RenderLifecycleTests PRIVATE UNICODE _UNICODE)
    target_link_libraries(RenderLifecycleTests PRIVATE user32 gdi32 d3d12 dxgi d3dcompiler windowscodecs ole32 wintrust)
    if(MSVC)
        target_compile_options(RenderLifecycleTests PRIVATE /W4 /permissive- /utf-8)
        set_property(SOURCE Tests/RenderLifecycleTests.cpp APPEND PROPERTY OBJECT_DEPENDS "${engine_headers}")
    endif()
    add_dependencies(RenderLifecycleTests CubeShader TextureAssets EnvironmentAssets)
    add_test(NAME RenderLifecycleTests COMMAND RenderLifecycleTests)
    # GPU-based shader instrumentation can take several minutes with the
    # height-fog transition and filtered shadow shaders on a cold driver cache.
    set_tests_properties(RenderLifecycleTests PROPERTIES LABELS "gpu" TIMEOUT 600)
    if(TARGET RenderBenchmark)
        add_test(NAME TemporalStabilityProbe COMMAND RenderBenchmark "${CMAKE_CURRENT_BINARY_DIR}/tests/temporal" --temporal)
        set_tests_properties(TemporalStabilityProbe PROPERTIES LABELS "gpu" TIMEOUT 180)
        add_test(NAME RasterFeatureProbe COMMAND RenderBenchmark "${CMAKE_CURRENT_BINARY_DIR}/tests/raster-features" --features-validate)
        if(TARGET DxrShaders)
            # GPU-based validation instruments the large RT shaders on first use (~26 min for RtMaterialTests on RTX 5090).
            add_test(NAME StandaloneRtProbe COMMAND RtBenchmark "${CMAKE_CURRENT_BINARY_DIR}/tests/standalone-rt" --validate)
            set_tests_properties(StandaloneRtProbe PROPERTIES LABELS "gpu" TIMEOUT 3600 SKIP_RETURN_CODE 77)
            add_test(NAME RasterRtSeparationProbe COMMAND RenderBenchmark "${CMAKE_CURRENT_BINARY_DIR}/tests/rt-separation" --separation-validate)
            set_tests_properties(RasterRtSeparationProbe PROPERTIES LABELS "gpu" TIMEOUT 3600) # GPU validation of raster+RT shaders: 554 s, 1334 s, 1498 s alone (2026-11-10); timed out at 1800 s in a full run.
        endif()
        set_tests_properties(RasterFeatureProbe PROPERTIES LABELS "gpu" TIMEOUT 600)
    endif()
endif()
if(BUILD_TESTING)
    add_executable(E999FileTests Tests/E999FileTests.cpp Engine/assets/E999File.cpp Engine/assets/Terrain.cpp)
    target_link_libraries(E999FileTests PRIVATE E999Exr windowscodecs ole32)
    target_include_directories(E999FileTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_compile_features(E999FileTests PRIVATE cxx_std_17)
    set_target_properties(E999FileTests PROPERTIES CXX_EXTENSIONS OFF)
    set_property(SOURCE Tests/E999FileTests.cpp APPEND PROPERTY
        OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/Engine/assets/E999File.h")
    if(MSVC)
        target_compile_options(E999FileTests PRIVATE /W4 /permissive- /utf-8)
    else()
        target_compile_options(E999FileTests PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    add_test(NAME E999FileTests COMMAND E999FileTests "${CMAKE_CURRENT_BINARY_DIR}/tests/e999")
endif()


add_executable(CreateE999Sample EXCLUDE_FROM_ALL Tools/CreateE999Sample.cpp
    Engine/assets/E999File.cpp Engine/assets/Terrain.cpp Engine/renderer/resources/CubeMesh.cpp)
target_link_libraries(CreateE999Sample PRIVATE E999Exr windowscodecs ole32)
target_include_directories(CreateE999Sample PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_features(CreateE999Sample PRIVATE cxx_std_17)
if(MSVC)
    target_compile_options(CreateE999Sample PRIVATE /W4 /permissive- /utf-8)
endif()
set_property(SOURCE Tools/CreateE999Sample.cpp APPEND PROPERTY OBJECT_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/Engine/assets/E999File.h;${CMAKE_CURRENT_SOURCE_DIR}/Engine/renderer/resources/CubeMesh.h;${CMAKE_CURRENT_SOURCE_DIR}/Engine/renderer/resources/Mesh.h")
add_custom_target(E999SampleAsset ALL
    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:Engine>/Assets"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/Assets/DemoCube.E999"
        "$<TARGET_FILE_DIR:Engine>/Assets/DemoCube.E999"
    VERBATIM)
add_dependencies(Engine E999SampleAsset)

add_library(cgltf STATIC ThirdParty/cgltf/cgltf.cpp)
target_include_directories(cgltf SYSTEM PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/cgltf")
set_property(SOURCE ThirdParty/cgltf/cgltf.cpp APPEND PROPERTY OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/cgltf/cgltf.h")
set(E999_MIKKTSPACE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/out/deps/MikkTSpace-3e895b49/source/MikkTSpace-3e895b49d05ea07e4c2133156cfa94369e19e409")
if(NOT EXISTS "${E999_MIKKTSPACE_ROOT}/mikktspace.c")
    message(FATAL_ERROR "MikkTSpace is required (import tangents): run Tools/FetchGameLibraries.ps1")
endif()
add_library(E999Conversion STATIC Tools/E999Converter/Converter.cpp Tools/E999Converter/ImageCodec.cpp Tools/E999Converter/Tangents.cpp "${E999_MIKKTSPACE_ROOT}/mikktspace.c" Engine/assets/E999File.cpp Engine/assets/Terrain.cpp)
target_include_directories(E999Conversion PRIVATE "${E999_MIKKTSPACE_ROOT}")
if(MSVC)
    set_source_files_properties("${E999_MIKKTSPACE_ROOT}/mikktspace.c" PROPERTIES COMPILE_OPTIONS "/w")
endif()
# Licence notices of the game-system libraries (Tools/FetchGameLibraries.ps1) next to the programs,
# like the other SDK *.license.txt files. MikkTSpace keeps its zlib-style notice in mikktspace.h.
file(STRINGS "${E999_MIKKTSPACE_ROOT}/mikktspace.h" e999_mikk_lines LIMIT_COUNT 22)
list(SUBLIST e999_mikk_lines 4 18 e999_mikk_notice)
list(JOIN e999_mikk_notice "\n" e999_mikk_notice)
file(WRITE "${CMAKE_BINARY_DIR}/mikktspace.license.txt" "MikkTSpace (mikktspace.c / mikktspace.h, commit 3e895b49)\n${e999_mikk_notice}\n")
add_custom_target(GameLibraryLicenses ALL
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${E999_RECAST_ROOT}/License.txt" "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/recastnavigation.license.txt"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${E999_TINYEXR_ROOT}/LICENSE" "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/tinyexr.license.txt"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${E999_TINYEXR_ROOT}/deps/miniz/LICENSE" "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/miniz.license.txt"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${E999_STB_ROOT}/LICENSE" "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/stb.license.txt"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_BINARY_DIR}/mikktspace.license.txt" "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/mikktspace.license.txt"
    VERBATIM)
target_include_directories(E999Conversion PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_features(E999Conversion PUBLIC cxx_std_17)
target_compile_definitions(E999Conversion PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
target_link_libraries(E999Conversion PRIVATE E999Exr cgltf windowscodecs ole32)
set_property(SOURCE Tools/E999Converter/Converter.cpp Tools/E999Converter/ImageCodec.cpp APPEND PROPERTY OBJECT_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/Tools/E999Converter/Converter.h;${CMAKE_CURRENT_SOURCE_DIR}/Tools/E999Converter/ImageCodec.h;${CMAKE_CURRENT_SOURCE_DIR}/Engine/assets/E999File.h;${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/cgltf/cgltf.h")
add_executable(E999Converter Tools/E999Converter/main.cpp)
target_link_libraries(E999Converter PRIVATE E999Conversion)
set_property(SOURCE Tools/E999Converter/main.cpp APPEND PROPERTY OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/Tools/E999Converter/Converter.h")
if(MSVC)
    target_compile_options(cgltf PRIVATE /W0)
    target_compile_options(E999Conversion PRIVATE /W4 /permissive- /utf-8)
    target_compile_options(E999Converter PRIVATE /W4 /permissive- /utf-8)
endif()

if(BUILD_TESTING)
    add_executable(E999ConverterTests Tests/E999ConverterTests.cpp Engine/renderer/resources/CubeMesh.cpp)
    target_link_libraries(E999ConverterTests PRIVATE E999Conversion)
    if(MSVC)
        target_compile_options(E999ConverterTests PRIVATE /W4 /permissive- /utf-8)
    endif()
    set_property(SOURCE Tests/E999ConverterTests.cpp APPEND PROPERTY OBJECT_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/Tools/E999Converter/Converter.h;${CMAKE_CURRENT_SOURCE_DIR}/Tools/E999Converter/ImageCodec.h;${CMAKE_CURRENT_SOURCE_DIR}/Engine/assets/E999File.h;${CMAKE_CURRENT_SOURCE_DIR}/Engine/renderer/resources/CubeMesh.h")
    add_test(NAME E999ConverterTests COMMAND E999ConverterTests "${CMAKE_CURRENT_BINARY_DIR}/tests/converter")
    add_test(NAME E999ConverterHelp COMMAND E999Converter --help)
endif()
if(BUILD_TESTING)
    add_executable(HdrImageTests Tests/HdrImageTests.cpp Engine/renderer/resources/HdrImage.cpp)
target_link_libraries(HdrImageTests PRIVATE E999Exr)
    target_include_directories(HdrImageTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_compile_features(HdrImageTests PRIVATE cxx_std_17)
    if(MSVC)
        target_compile_options(HdrImageTests PRIVATE /W4 /permissive- /utf-8)
    endif()
    add_test(NAME HdrImageTests COMMAND HdrImageTests
        "${CMAKE_CURRENT_SOURCE_DIR}/Assets/Environments/Studio.hdr"
        "${CMAKE_CURRENT_BINARY_DIR}/tests/hdr")
endif()

add_dependencies(Editor TextureAssets EnvironmentAssets)
if(TARGET DxrShaders)
    add_dependencies(Editor DxrShaders)
endif()

file(GLOB raster_compilers "C:/Program Files (x86)/Windows Kits/10/bin/*/x64/fxc.exe")
list(SORT raster_compilers COMPARE NATURAL ORDER DESCENDING)
find_program(E999_FXC NAMES fxc)
if(NOT E999_FXC AND raster_compilers)
 list(GET raster_compilers 0 E999_FXC)
endif()
if(E999_FXC)
 set(raster_entries
    "Cube:VSMain:vs_5_1"
    "Cube:PSMain:ps_5_1"
    "Cube:FastPS:ps_5_1"
    "Cube:SsrComposePS:ps_5_1"
    "Cube:ShadowPS:ps_5_1"
    "Cube:GlassPS:ps_5_1"
    "Cube:SkyVS:vs_5_1"
    "Cube:SkyPS:ps_5_1"
    "Cube:GlassOitPS:ps_5_1"
    "Cube:FogPS:ps_5_1"
    "Cube:FogHalfPS:ps_5_1"
    "Cube:FogComposePS:ps_5_1"
    "Cube:FogReferencePS:ps_5_1"
    "Cube:FogComposeReferencePS:ps_5_1"
    "Cube:SsaoPS:ps_5_1"
    "Cube:SsaoBlurPS:ps_5_1"
    "Cube:SsaoDebugPS:ps_5_1"
    "Cube:HybridGiPS:ps_5_1"
    "Cube:HybridGiBlurPS:ps_5_1"
    "Cube:PrepassVS:vs_5_1"
    "Cube:MotionPS:ps_5_1"
    "Cube:ShadowVS:vs_5_1"
    "Cube:ShadowMaskPS:ps_5_1"
    "Cube:PrepassSolidPS:ps_5_1"
    "Cube:PrepassSolidMotionPS:ps_5_1"
    "Cube:PrepassMaskPS:ps_5_1"
    "Cube:PrepassMaskMotionPS:ps_5_1"
    "Cube:PSMainDecals:ps_5_1"
    "Cube:FastDecalsPS:ps_5_1"
    "Cube:OutlineVS:vs_5_1"
    "Cube:OutlinePS:ps_5_1"
    "Cube:PrecipitationPS:ps_5_1"
    "PostProcess:PostVS:vs_5_1"
    "PostProcess:PostPS:ps_5_1"
    "PostProcess:BloomExtractPS:ps_5_1"
    "PostProcess:BloomBlurPS:ps_5_1"
    "PostProcess:OitComposePS:ps_5_1"
    "PostProcess:MeterPS:ps_5_1"
    "PostProcess:TaaPS:ps_5_1"
    "Cube:ProbeFilterPS:ps_5_1"
    "Display:CSMain:cs_5_1"
    "Display:VSOverlay:vs_5_1"
    "Display:PSOverlay:ps_5_1"
    "Sprite2D:SpriteVS:vs_5_1"
    "Sprite2D:SpritePS:ps_5_1"
    "Sprite2D:OccluderPS:ps_5_1"
    "Occlusion:ClearCS:cs_5_1"
    "Occlusion:HiZCS:cs_5_1"
    "Occlusion:HiZArrayCS:cs_5_1"
    "Occlusion:CullCS:cs_5_1"
 )
 set(raster_outputs)
 foreach(item IN LISTS raster_entries)
  string(REPLACE ":" ";" pieces "${item}")
  list(GET pieces 0 shader)
  list(GET pieces 1 entry)
  list(GET pieces 2 profile)
  set(output "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/Shaders/${shader}_${entry}_${profile}.cso")
  set(debug_flag)
  if(CMAKE_BUILD_TYPE STREQUAL "Debug")
   set(debug_flag /Zi)
  endif()
  add_custom_command(OUTPUT "${output}"
   COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/Shaders"
   COMMAND "${E999_FXC}" /nologo /Ges /O3 /enable_unbounded_descriptor_tables ${debug_flag} /T ${profile} /E ${entry} /Fo "${output}" "${CMAKE_CURRENT_SOURCE_DIR}/Shaders/raster/${shader}.hlsl"
   DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/Shaders/raster/${shader}.hlsl" VERBATIM)
  list(APPEND raster_outputs "${output}")
  # D3D11 backend (V4): the same entry as SM 5.0 with E999_D3D11 (no register spaces); Occlusion is D3D12-only GPU culling.
  if(NOT shader STREQUAL "Occlusion")
   string(REPLACE "_5_1" "_5_0" profile11 "${profile}")
   set(output11 "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/Shaders/${shader}_${entry}_${profile11}.cso")
   add_custom_command(OUTPUT "${output11}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/Shaders"
    COMMAND "${E999_FXC}" /nologo /Ges /O3 /D E999_D3D11=1 ${debug_flag} /T ${profile11} /E ${entry} /Fo "${output11}" "${CMAKE_CURRENT_SOURCE_DIR}/Shaders/raster/${shader}.hlsl"
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/Shaders/raster/${shader}.hlsl" VERBATIM)
   list(APPEND raster_outputs "${output11}")
  endif()
  # Hybrid tier (V4): the camera and post shaders again as DXIL SM 6.5 with E999_HYBRID (inline ray queries). A pipeline
  # state cannot mix DXBC and DXIL stages, so a hybrid raster pipeline loads every Cube / PostProcess entry from here.
  if(E999_DXC AND (shader STREQUAL "Cube" OR shader STREQUAL "PostProcess"))
   string(REPLACE "_5_1" "_6_5" profile65 "${profile}")
   set(output65 "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/Shaders/${shader}_${entry}_${profile65}.cso")
   add_custom_command(OUTPUT "${output65}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/Shaders"
    COMMAND "${E999_DXC}" -nologo -HV 2018 -O3 -D E999_HYBRID=1 -T ${profile65} -E ${entry} -Fo "${output65}" "${CMAKE_CURRENT_SOURCE_DIR}/Shaders/raster/${shader}.hlsl"
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/Shaders/raster/${shader}.hlsl" VERBATIM)
   list(APPEND raster_outputs "${output65}")
  endif()
 endforeach()
 add_custom_target(RasterShaders ALL DEPENDS ${raster_outputs})
 add_dependencies(RasterShaders CubeShader)
 foreach(runtime Engine Editor RenderBenchmark RenderLifecycleTests)
  if(TARGET ${runtime})
   add_dependencies(${runtime} RasterShaders)
  endif()
 endforeach()
endif()


if(BUILD_TESTING)
 add_executable(DisplayScalerTests Tests/DisplayScalerTests.cpp)
 target_link_libraries(DisplayScalerTests PRIVATE EngineRuntime)
 add_dependencies(DisplayScalerTests CubeShader)
 if(TARGET RasterShaders)
  add_dependencies(DisplayScalerTests RasterShaders)
 endif()
 add_test(NAME DisplayScalerTests COMMAND DisplayScalerTests)
 set_tests_properties(DisplayScalerTests PROPERTIES TIMEOUT 120 LABELS gpu)
 if(MSVC AND CMAKE_GENERATOR MATCHES "Ninja")
  set_property(SOURCE Tests/DisplayScalerTests.cpp APPEND PROPERTY OBJECT_DEPENDS "${engine_headers}")
 endif()
endif()


add_custom_target(StudioAssets ALL
 COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/Assets/Studio" "$<TARGET_FILE_DIR:Editor>/Assets/Studio" VERBATIM)
add_dependencies(Editor StudioAssets)
add_custom_target(EditorAssets ALL
 COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/Assets/Editor" "$<TARGET_FILE_DIR:Editor>/Assets/Editor" VERBATIM)
add_dependencies(Editor EditorAssets)
add_custom_target(EngineSdk ALL
 COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/Sdk" "$<TARGET_FILE_DIR:Editor>/Sdk" VERBATIM)
add_dependencies(Editor EngineSdk)
add_custom_target(EditorDocs ALL
 COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/Docs" "$<TARGET_FILE_DIR:Editor>/Docs" VERBATIM)
add_dependencies(Editor EditorDocs)
if(E999_EDITOR_QT)
 set_property(SOURCE Editor/qt/scene/SceneTools.cpp Editor/qt/assets/AssetService.cpp APPEND PROPERTY OBJECT_DEPENDS "${engine_headers}")
endif()
add_dependencies(Engine StudioAssets)
find_program(E999_RUBY NAMES ruby HINTS "C:/Ruby40-x64/bin")
option(E999_BUNDLE_RUBY "Bundle installed Ruby runtime for portable Studio" ON)
if(E999_RUBY AND E999_BUNDLE_RUBY)
 get_filename_component(ruby_bin "${E999_RUBY}" DIRECTORY)
 get_filename_component(ruby_root "${ruby_bin}" DIRECTORY)
 file(GLOB ruby_dlls "${ruby_bin}/*.dll")
 add_custom_command(OUTPUT "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/Runtime/ruby/runtime.ready"
  COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:Editor>/Runtime/ruby/bin"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different "${E999_RUBY}" ${ruby_dlls} "$<TARGET_FILE_DIR:Editor>/Runtime/ruby/bin"
  COMMAND ${CMAKE_COMMAND} -E copy_directory "${ruby_bin}/ruby_builtin_dlls" "$<TARGET_FILE_DIR:Editor>/Runtime/ruby/bin/ruby_builtin_dlls"
  COMMAND ${CMAKE_COMMAND} -E copy_directory "${ruby_root}/lib/ruby" "$<TARGET_FILE_DIR:Editor>/Runtime/ruby/lib/ruby"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different "${ruby_root}/LICENSE.txt" "$<TARGET_FILE_DIR:Editor>/Runtime/ruby/LICENSE.txt"
  COMMAND ${CMAKE_COMMAND} -E touch "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/Runtime/ruby/runtime.ready"
  DEPENDS "${E999_RUBY}" ${ruby_dlls} "${ruby_bin}/ruby_builtin_dlls/ruby_builtin_dlls.manifest" VERBATIM)
 add_custom_target(RubyRuntime ALL DEPENDS "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/Runtime/ruby/runtime.ready")
 add_dependencies(Editor RubyRuntime)
 add_dependencies(Engine RubyRuntime)
endif()



if(BUILD_TESTING)
 add_executable(StudioProjectTests Tests/StudioProjectTests.cpp)
 target_link_libraries(StudioProjectTests PRIVATE EngineRuntime)
 add_dependencies(StudioProjectTests StudioAssets)
 if(TARGET RubyRuntime)
  add_dependencies(StudioProjectTests RubyRuntime)
 endif()
 add_test(NAME StudioProjectTests COMMAND StudioProjectTests)
 set_tests_properties(StudioProjectTests PROPERTIES TIMEOUT 20)
 if(MSVC AND CMAKE_GENERATOR MATCHES "Ninja")
  set_property(SOURCE Tests/StudioProjectTests.cpp APPEND PROPERTY OBJECT_DEPENDS "${engine_headers};${CMAKE_CURRENT_SOURCE_DIR}/Editor/project/ProjectDocument.h;${CMAKE_CURRENT_SOURCE_DIR}/Editor/scripting/RubyRunner.h")
 endif()
endif()



if(BUILD_TESTING)
 add_test(NAME StudioEmbeddedSmoke COMMAND Editor --studio-smoke)
 set_tests_properties(StudioEmbeddedSmoke PROPERTIES TIMEOUT 480 RUN_SERIAL TRUE LABELS "gpu;editor" ENVIRONMENT "E999_SMOKE_LIMIT=450") # cold driver PSO compile of PureRt after a shader change
endif()
if(BUILD_TESTING)
 add_executable(PhysicsTests Tests/PhysicsTests.cpp)
 target_link_libraries(PhysicsTests PRIVATE EngineRuntime)
 add_dependencies(PhysicsTests StudioAssets)
 if(TARGET RubyRuntime)
  add_dependencies(PhysicsTests RubyRuntime)
 endif()
 if(MSVC AND CMAKE_GENERATOR MATCHES "Ninja")
  set_property(SOURCE Tests/PhysicsTests.cpp APPEND PROPERTY OBJECT_DEPENDS "${engine_headers}")
 endif()
 add_test(NAME PhysicsTests COMMAND PhysicsTests)
 if(TARGET DxrShaders)
  add_executable(RtHistoryTests Tests/RtHistoryTests.cpp)
  target_link_libraries(RtHistoryTests PRIVATE EngineRuntime d3dcompiler)
  add_dependencies(RtHistoryTests DxrShaders)
  add_test(NAME RtHistoryTests COMMAND RtHistoryTests --quick)  # GBV RT PSO exceeded 16 GB after the RT cinema shader (2026-12-02); full GBV: run without --quick
  # GPU-based validation run: about 470 s on an RTX 5090.
set_tests_properties(RtHistoryTests PROPERTIES TIMEOUT 3600 LABELS gpu RUN_SERIAL TRUE SKIP_RETURN_CODE 77) # GBV: 1685 s in a full run; timed out at 1800 s under load (2026-11-10).
 endif()
 add_test(NAME CpuPhysicsFallbackTests COMMAND PhysicsTests --cpu-only)
add_executable(ClothTests Tests/ClothTests.cpp)
target_link_libraries(ClothTests PRIVATE EngineRuntime)
add_test(NAME ClothTests COMMAND ClothTests)
set_tests_properties(ClothTests PROPERTIES TIMEOUT 120 LABELS cpu)
 set_tests_properties(CpuPhysicsFallbackTests PROPERTIES TIMEOUT 90 LABELS cpu)
 set_tests_properties(PhysicsTests PROPERTIES TIMEOUT 90 LABELS gpu)
 add_executable(SceneSwitchTests Tests/SceneSwitchTests.cpp)
 target_link_libraries(SceneSwitchTests PRIVATE EngineRuntime)
 add_dependencies(SceneSwitchTests Engine StudioAssets)
 add_test(NAME SceneSwitchTests COMMAND SceneSwitchTests)
 set_tests_properties(SceneSwitchTests PROPERTIES TIMEOUT 180 RUN_SERIAL TRUE LABELS gpu)
endif()
add_custom_target(PhysicsDemo ALL
 COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/Assets/PhysicsDemo" "$<TARGET_FILE_DIR:Editor>/Assets/PhysicsDemo" VERBATIM)
add_dependencies(Editor PhysicsDemo)
add_custom_target(PhysicsShowcase ALL
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/Assets/PhysicsShowcase" "$<TARGET_FILE_DIR:Editor>/Assets/PhysicsShowcase" VERBATIM)
add_dependencies(Editor PhysicsShowcase)
add_custom_target(Platformer2D ALL
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/Assets/Platformer2D" "$<TARGET_FILE_DIR:Editor>/Assets/Platformer2D" VERBATIM)
add_dependencies(Editor Platformer2D)
if(BUILD_TESTING AND E999_EDITOR_QT)
 add_executable(ProductionToolsTests Tests/ProductionToolsTests.cpp Editor/qt/tools/ProductionTools.cpp Editor/qt/assets/AssetService.cpp)
 add_executable(ViewportMoveTests Tests/ViewportMoveTests.cpp Editor/qt/scene/ViewportGizmo.cpp Editor/qt/scene/ScenePick.cpp)
 add_executable(EditorInteractionTests Tests/EditorInteractionTests.cpp Editor/qt/ui/LineIcons.cpp Editor/qt/scene/ScenePick.cpp Editor/qt/tools/CommandPalette.cpp Editor/qt/tools/GraphicsDock.cpp Editor/qt/tools/GraphicsScriptBody.cpp Editor/qt/scene/ViewportGizmo.cpp Editor/qt/scene/ViewportDropTarget.cpp Editor/qt/scene/SceneTools.cpp Editor/qt/tools/SequenceEditor.cpp Editor/qt/tools/VfxEditor.cpp Editor/qt/assets/AssetsWindow.cpp Editor/qt/assets/BuiltInAssets.cpp Editor/qt/material/MaterialGraphEditor.cpp Editor/qt/character/CharacterCreator.cpp Editor/qt/assets/AssetService.cpp)
 target_link_libraries(EditorInteractionTests PRIVATE EngineRuntime E999Conversion Qt6::Widgets ole32 shell32)
 set_property(SOURCE Tests/EditorInteractionTests.cpp APPEND PROPERTY OBJECT_DEPENDS "${engine_headers};${CMAKE_CURRENT_SOURCE_DIR}/Editor/qt/scene/SceneTools.h;${CMAKE_CURRENT_SOURCE_DIR}/Editor/qt/scene/ViewportGizmo.h;${CMAKE_CURRENT_SOURCE_DIR}/Editor/qt/scene/ViewportDropTarget.h")
 add_dependencies(EditorInteractionTests Editor)
 add_test(NAME EditorInteractionTests COMMAND EditorInteractionTests)
 set_tests_properties(EditorInteractionTests PROPERTIES TIMEOUT 30 RUN_SERIAL TRUE)
 target_link_libraries(ViewportMoveTests PRIVATE EngineRuntime Qt6::Widgets)
 set_property(SOURCE Tests/ViewportMoveTests.cpp Editor/qt/scene/ViewportGizmo.cpp APPEND PROPERTY OBJECT_DEPENDS "${engine_headers};${CMAKE_CURRENT_SOURCE_DIR}/Editor/qt/scene/ViewportGizmo.h")
 add_dependencies(ViewportMoveTests Editor)
 add_test(NAME ViewportMoveTests COMMAND ViewportMoveTests)
 set_tests_properties(ViewportMoveTests PROPERTIES TIMEOUT 30 RUN_SERIAL TRUE ENVIRONMENT "QT_QPA_PLATFORM_PLUGIN_PATH=${CMAKE_CURRENT_SOURCE_DIR}/out/deps/Qt/6.8.3/msvc2022_64/plugins/platforms")
 target_link_libraries(ProductionToolsTests PRIVATE EngineRuntime E999Conversion Qt6::Widgets)
 add_dependencies(ProductionToolsTests GameplayAdvancedDemo)
 set_property(SOURCE Tests/ProductionToolsTests.cpp Editor/qt/tools/ProductionTools.cpp APPEND PROPERTY OBJECT_DEPENDS "${engine_headers};${CMAKE_CURRENT_SOURCE_DIR}/Editor/qt/tools/ProductionTools.h;${CMAKE_CURRENT_SOURCE_DIR}/Editor/qt/tools/AnimationDocument.h;${CMAKE_CURRENT_SOURCE_DIR}/Editor/qt/assets/AssetService.h")
 add_test(NAME StudioProductionToolsSmoke COMMAND Editor --studio-smoke --production-tools-smoke "${CMAKE_CURRENT_SOURCE_DIR}/Assets/GameplayAdvancedDemo/Gameplay.e999project")
 set_tests_properties(StudioProductionToolsSmoke PROPERTIES TIMEOUT 200 RUN_SERIAL TRUE LABELS "gpu;editor")
 add_test(NAME ProductionToolsTests COMMAND ProductionToolsTests -platform offscreen)
 set_tests_properties(ProductionToolsTests PROPERTIES TIMEOUT 60 RUN_SERIAL TRUE ENVIRONMENT "QT_QPA_PLATFORM_PLUGIN_PATH=${CMAKE_CURRENT_SOURCE_DIR}/out/deps/Qt/6.8.3/msvc2022_64/plugins/platforms")
 # VS Code debugger bridge (DAP over 127.0.0.1) and the VS Code command line.
 add_executable(DapServerTests Tests/DapServerTests.cpp Editor/qt/code/DapServer.cpp Editor/qt/code/VsCode.cpp)
 target_include_directories(DapServerTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
 target_compile_features(DapServerTests PRIVATE cxx_std_17)
 target_compile_options(DapServerTests PRIVATE /utf-8)
 target_link_libraries(DapServerTests PRIVATE Qt6::Core Qt6::Network)
 add_dependencies(DapServerTests Editor)
 add_test(NAME DapServerTests COMMAND DapServerTests)
 set_tests_properties(DapServerTests PROPERTIES TIMEOUT 60)
 add_executable(EditorSaveTests Tests/EditorSaveTests.cpp Editor/qt/storage/SaveService.cpp)
 target_include_directories(EditorSaveTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
 target_compile_features(EditorSaveTests PRIVATE cxx_std_17)
 target_compile_options(EditorSaveTests PRIVATE /utf-8)
 target_link_libraries(EditorSaveTests PRIVATE Qt6::Core)
 set_property(SOURCE Tests/EditorSaveTests.cpp Editor/qt/storage/SaveService.cpp APPEND PROPERTY OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/Editor/qt/storage/SaveService.h")
 add_dependencies(EditorSaveTests Editor)
 add_test(NAME EditorSaveTests COMMAND EditorSaveTests)
 set_tests_properties(EditorSaveTests PROPERTIES TIMEOUT 20)
add_executable(ProjectTemplateTests Tests/ProjectTemplateTests.cpp Editor/qt/project/ProjectCreation.cpp)
target_include_directories(ProjectTemplateTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_options(ProjectTemplateTests PRIVATE /utf-8)
target_link_libraries(ProjectTemplateTests PRIVATE EngineRuntime Qt6::Widgets)
set_property(SOURCE Tests/ProjectTemplateTests.cpp Editor/qt/project/ProjectCreation.cpp APPEND PROPERTY OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/Editor/qt/project/ProjectCreation.h")
add_dependencies(ProjectTemplateTests Editor StudioAssets)
add_test(NAME ProjectTemplateTests COMMAND ProjectTemplateTests)
set_tests_properties(ProjectTemplateTests PROPERTIES TIMEOUT 60)
add_executable(ProjectShareTests Tests/ProjectShareTests.cpp Editor/qt/project/ProjectShare.cpp)
target_include_directories(ProjectShareTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_options(ProjectShareTests PRIVATE /utf-8)
target_link_libraries(ProjectShareTests PRIVATE EngineRuntime Qt6::Core)
set_property(SOURCE Tests/ProjectShareTests.cpp Editor/qt/project/ProjectShare.cpp APPEND PROPERTY OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/Editor/qt/project/ProjectShare.h")
add_dependencies(ProjectShareTests Editor)
add_test(NAME ProjectShareTests COMMAND ProjectShareTests)
set_tests_properties(ProjectShareTests PROPERTIES TIMEOUT 120)
endif()

if(BUILD_TESTING)
 add_executable(SceneAssetTests Tests/SceneAssetTests.cpp Editor/qt/assets/AssetService.cpp)
 target_link_libraries(SceneAssetTests PRIVATE EngineRuntime E999Conversion)
 add_dependencies(SceneAssetTests TextureAssets E999SampleAsset)
 set_property(SOURCE Tests/SceneAssetTests.cpp APPEND PROPERTY OBJECT_DEPENDS "${engine_headers};${CMAKE_CURRENT_SOURCE_DIR}/Editor/qt/assets/AssetService.h")
 add_test(NAME SceneAssetTests COMMAND SceneAssetTests)
 set_tests_properties(SceneAssetTests PROPERTIES TIMEOUT 45 LABELS "gpu;editor;assets")
endif()
if(BUILD_TESTING AND E999_EDITOR_QT)
 add_test(NAME StudioGpuPhysicsSmoke COMMAND Editor --studio-smoke "${CMAKE_CURRENT_SOURCE_DIR}/Assets/PhysicsDemo/PhysicsDemo.e999project")
 set_tests_properties(StudioGpuPhysicsSmoke PROPERTIES TIMEOUT 200 RUN_SERIAL TRUE LABELS "gpu;editor;physics")
endif()
if(BUILD_TESTING AND E999_EDITOR_QT)
 add_test(NAME SceneEditorSmoke COMMAND Editor --scene-assets-smoke)
 set_tests_properties(SceneEditorSmoke PROPERTIES TIMEOUT 200 RUN_SERIAL TRUE LABELS "gpu;editor;assets")
endif()

# The outer single-file launcher has no Qt or installed Visual C++ runtime dependency.
add_executable(GameLauncher WIN32 Tools/packaging/GameLauncher.cpp Tools/packaging/GamePackage.cpp)
target_include_directories(GameLauncher PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_features(GameLauncher PRIVATE cxx_std_17)
target_compile_definitions(GameLauncher PRIVATE UNICODE _UNICODE)
target_compile_options(GameLauncher PRIVATE /W4 /utf-8)
set_target_properties(GameLauncher PROPERTIES MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
target_link_libraries(GameLauncher PRIVATE bcrypt cabinet shell32 ole32 user32)
# Per-user editor installer stub (EditorSetup.cpp); ExportService::EditorInstaller appends the kit.
add_executable(EditorSetup WIN32 Tools/packaging/EditorSetup.cpp Tools/packaging/GamePackage.cpp)
target_include_directories(EditorSetup PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_features(EditorSetup PRIVATE cxx_std_17)
target_compile_definitions(EditorSetup PRIVATE UNICODE _UNICODE)
target_compile_options(EditorSetup PRIVATE /W4 /utf-8)
set_target_properties(EditorSetup PROPERTIES MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
target_link_libraries(EditorSetup PRIVATE bcrypt cabinet shell32 ole32 user32 advapi32 uuid comctl32 gdi32)
add_executable(GameExporter Tools/packaging/GameExporter.cpp Tools/packaging/GamePackage.cpp Editor/qt/export/ExportService.cpp)
target_link_libraries(GameExporter PRIVATE EngineRuntime bcrypt cabinet)
add_executable(ExportRuntimeTests Tests/ExportRuntimeTests.cpp Tools/packaging/GamePackage.cpp Editor/qt/export/ExportService.cpp)
target_link_libraries(ExportRuntimeTests PRIVATE EngineRuntime DirectXTex bcrypt cabinet)
add_test(NAME ExportRuntimeTests COMMAND ExportRuntimeTests)
set_tests_properties(ExportRuntimeTests PROPERTIES TIMEOUT 120)
set(package_headers "${CMAKE_CURRENT_SOURCE_DIR}/Tools/packaging/GamePackage.h;${CMAKE_CURRENT_SOURCE_DIR}/Editor/qt/export/ExportService.h")
set_property(SOURCE Tools/packaging/GameLauncher.cpp Tools/packaging/GamePackage.cpp Tools/packaging/GameExporter.cpp Editor/qt/export/ExportService.cpp APPEND PROPERTY OBJECT_DEPENDS "${package_headers};${engine_headers}")
if(E999_EDITOR_QT)
 set_property(SOURCE Editor/qt/QtStudioApplication.cpp APPEND PROPERTY OBJECT_DEPENDS "${package_headers}")
 add_dependencies(Editor GameLauncher GameExporter EditorSetup)
endif()

# Copy app-local DLLs from the official VS redistributable directory, never System32.
get_filename_component(msvc_bin "${CMAKE_CXX_COMPILER}" DIRECTORY)
get_filename_component(msvc_root "${msvc_bin}/../../../../../.." ABSOLUTE)
file(GLOB vc_crt_dirs "${msvc_root}/Redist/MSVC/*/x64/Microsoft.VC*.CRT")
list(SORT vc_crt_dirs COMPARE NATURAL ORDER DESCENDING)
if(vc_crt_dirs)
 list(GET vc_crt_dirs 0 vc_crt)
 file(GLOB vc_crt_dlls "${vc_crt}/*.dll")
 add_custom_target(DistributionRuntime ALL
  COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/Runtime/VC"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different ${vc_crt_dlls} "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/Runtime/VC"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different ${vc_crt_dlls} "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}"
  VERBATIM)
 if(CMAKE_BUILD_TYPE STREQUAL "Release")
  add_custom_command(TARGET DistributionRuntime POST_BUILD COMMAND ${CMAKE_COMMAND} -E touch "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/Runtime/release.ready")
 endif()
 add_dependencies(Editor DistributionRuntime)
 add_dependencies(Engine DistributionRuntime)
else()
 message(WARNING "MSVC redistributable files unavailable: distribution export will report missing runtime DLLs.")
endif()
if(BUILD_TESTING)
 add_executable(GamePackageTests Tests/GamePackageTests.cpp Tools/packaging/GamePackage.cpp)
 target_include_directories(GamePackageTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
 target_compile_features(GamePackageTests PRIVATE cxx_std_17)
 target_compile_options(GamePackageTests PRIVATE /W4 /utf-8)
 target_link_libraries(GamePackageTests PRIVATE bcrypt cabinet)
 set_property(SOURCE Tests/GamePackageTests.cpp APPEND PROPERTY OBJECT_DEPENDS "${package_headers}")
 add_dependencies(GamePackageTests GameLauncher)
 add_test(NAME GamePackageTests COMMAND GamePackageTests "$<TARGET_FILE:GameLauncher>")
 set_tests_properties(GamePackageTests PROPERTIES TIMEOUT 30)
 add_executable(EditorSetupTests Tests/EditorSetupTests.cpp Tools/packaging/GamePackage.cpp)
 target_include_directories(EditorSetupTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
 target_compile_features(EditorSetupTests PRIVATE cxx_std_17)
 target_compile_options(EditorSetupTests PRIVATE /W4 /utf-8)
 target_link_libraries(EditorSetupTests PRIVATE bcrypt cabinet)
 add_dependencies(EditorSetupTests EditorSetup)
 add_test(NAME EditorSetupTests COMMAND EditorSetupTests "$<TARGET_FILE:EditorSetup>")
 set_tests_properties(EditorSetupTests PROPERTIES TIMEOUT 120)
endif()

if(BUILD_TESTING AND TARGET Editor AND E999_EDITOR_QT)
 add_test(NAME StudioWorkflowSmoke COMMAND Editor --workflow-smoke)
 set_tests_properties(StudioWorkflowSmoke PROPERTIES TIMEOUT 200 RUN_SERIAL TRUE LABELS "gpu;editor;workflow")
endif()


add_custom_target(GameplayDemo ALL
 COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/Assets/GameplayDemo" "$<TARGET_FILE_DIR:Editor>/Assets/GameplayDemo" VERBATIM)
add_dependencies(Editor GameplayDemo)
if(BUILD_TESTING AND E999_EDITOR_QT)
 add_test(NAME StudioGameplaySmoke COMMAND Editor --studio-smoke "${CMAKE_CURRENT_SOURCE_DIR}/Assets/GameplayDemo/GameplayDemo.e999project")
 set_tests_properties(StudioGameplaySmoke PROPERTIES TIMEOUT 200 RUN_SERIAL TRUE LABELS "gpu;editor;gameplay")
endif()

if(E999_EDITOR_QT)
 target_sources(Editor PRIVATE Editor/qt/scene/ViewportGizmo.cpp Editor/qt/scene/ViewportGizmo.h)
 set_property(SOURCE Editor/qt/scene/ViewportGizmo.cpp Editor/qt/QtStudioApplication.cpp APPEND PROPERTY OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/Editor/qt/scene/ViewportGizmo.h;${CMAKE_CURRENT_SOURCE_DIR}/Engine/authoring/Hierarchy.h")
endif()

if(BUILD_TESTING AND E999_EDITOR_QT)
 add_test(NAME StudioGizmoSmoke COMMAND Editor --gizmo-smoke)
 set_tests_properties(StudioGizmoSmoke PROPERTIES TIMEOUT 200 RUN_SERIAL TRUE LABELS "gpu;editor;hierarchy")
endif()

set_property(SOURCE Tests/StudioProjectTests.cpp Editor/qt/scene/SceneTools.cpp APPEND PROPERTY OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/Engine/authoring/Hierarchy.h")

if(BUILD_TESTING AND E999_EDITOR_QT)
 add_test(NAME StudioLightCameraSmoke COMMAND Editor --lighting-smoke)
 set_tests_properties(StudioLightCameraSmoke PROPERTIES TIMEOUT 200 RUN_SERIAL TRUE LABELS "gpu;editor;lighting")
endif()

set_property(SOURCE Engine/authoring/ProjectDocument.cpp Engine/scripting/RubyRunner.cpp Engine/core/Engine.cpp Editor/qt/QtStudioApplication.cpp Editor/qt/scene/SceneTools.cpp APPEND PROPERTY OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/Engine/authoring/RuntimeScene.h")

if(BUILD_TESTING)
 add_executable(EditorProductionTests Tests/EditorProductionTests.cpp)
 target_link_libraries(EditorProductionTests PRIVATE EngineRuntime)
 add_dependencies(EditorProductionTests RubyRuntime)
 set_property(SOURCE Tests/EditorProductionTests.cpp APPEND PROPERTY OBJECT_DEPENDS "${engine_headers};${CMAKE_CURRENT_SOURCE_DIR}/Engine/authoring/RuntimeScene.h")
 add_test(NAME EditorProductionTests COMMAND EditorProductionTests)
 set_tests_properties(EditorProductionTests PROPERTIES TIMEOUT 45 LABELS "editor;production")
endif()

if(BUILD_TESTING AND E999_EDITOR_QT)
 add_test(NAME StudioProductionSmoke COMMAND Editor --production-smoke)
 set_tests_properties(StudioProductionSmoke PROPERTIES TIMEOUT 200 RUN_SERIAL TRUE LABELS "gpu;editor;production")
endif()

set_property(SOURCE Editor/qt/scene/ViewportGizmo.cpp APPEND PROPERTY OBJECT_DEPENDS "${engine_headers};${CMAKE_CURRENT_SOURCE_DIR}/Engine/authoring/AuthoringSession.h;${CMAKE_CURRENT_SOURCE_DIR}/Engine/core/EngineControls.h")

if(BUILD_TESTING)
 add_executable(GameServicesTests Tests/GameServicesTests.cpp)
 target_link_libraries(GameServicesTests PRIVATE EngineRuntime)
 add_dependencies(GameServicesTests StudioAssets CubeShader)
 if(E999_RUBY AND E999_BUNDLE_RUBY)
  add_dependencies(GameServicesTests RubyRuntime)
 endif()
 set_property(SOURCE Tests/GameServicesTests.cpp APPEND PROPERTY OBJECT_DEPENDS "${engine_headers}")
 add_test(NAME GameServicesTests COMMAND GameServicesTests)
 add_test(NAME CpuGameServicesTests COMMAND GameServicesTests --cpu-physics)
 set_tests_properties(CpuGameServicesTests PROPERTIES TIMEOUT 120 RUN_SERIAL TRUE)
 set_tests_properties(GameServicesTests PROPERTIES TIMEOUT 90 RUN_SERIAL TRUE)
endif()

add_custom_target(GameSystemsDemo ALL
 COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/Assets/GameSystemsDemo" "$<TARGET_FILE_DIR:Editor>/Assets/GameSystemsDemo" VERBATIM)
add_dependencies(Editor GameSystemsDemo)

if(MSVC)
 foreach(runtime_target Engine Editor GameServicesTests)
  if(TARGET ${runtime_target})
   target_sources(${runtime_target} PRIVATE Engine/core/GameRuntime.manifest)
  endif()
 endforeach()
endif()

if(BUILD_TESTING)
 if(E999_RUBY)
  add_test(NAME GameServicesRubyTests COMMAND "${E999_RUBY}" "${CMAKE_CURRENT_SOURCE_DIR}/Tests/GameServicesRubyTests.rb")
 endif()
 if(E999_EDITOR_QT)
  add_test(NAME StudioGameSystemsSmoke COMMAND Editor --studio-smoke "${CMAKE_CURRENT_SOURCE_DIR}/Assets/GameSystemsDemo/GameSystems.e999project")
  set_tests_properties(StudioGameSystemsSmoke PROPERTIES TIMEOUT 200 RUN_SERIAL TRUE LABELS "gpu;editor;gameplay")
 endif()
endif()

add_custom_target(SkeletalDemo ALL COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/Assets/SkeletalDemo" "$<TARGET_FILE_DIR:Editor>/Assets/SkeletalDemo" VERBATIM)
add_dependencies(Editor SkeletalDemo)
if(BUILD_TESTING)
 add_executable(SkeletonTests Tests/SkeletonTests.cpp)
 target_link_libraries(SkeletonTests PRIVATE EngineRuntime E999Conversion)
 add_dependencies(SkeletonTests StudioAssets CubeShader)
 if(TARGET RubyRuntime)
  add_dependencies(SkeletonTests RubyRuntime)
 endif()
 set_property(SOURCE Tests/SkeletonTests.cpp APPEND PROPERTY OBJECT_DEPENDS "${engine_headers}")
 add_test(NAME SkeletonTests COMMAND SkeletonTests "${CMAKE_CURRENT_SOURCE_DIR}/Assets/SkeletalDemo/Mannequin.glb")
 add_test(NAME CpuSkeletonPhysicsTests COMMAND SkeletonTests "${CMAKE_CURRENT_SOURCE_DIR}/Assets/GameplayAdvancedDemo/Mannequin.glb" --cpu-physics)
 set_tests_properties(CpuSkeletonPhysicsTests PROPERTIES TIMEOUT 120 RUN_SERIAL TRUE)
 set_tests_properties(SkeletonTests PROPERTIES TIMEOUT 90 RUN_SERIAL TRUE)
endif()

if(BUILD_TESTING AND E999_EDITOR_QT)
 add_test(NAME StudioSkeletalSmoke COMMAND Editor --studio-smoke "${CMAKE_CURRENT_SOURCE_DIR}/Assets/SkeletalDemo/Skeletal.e999project")
 set_tests_properties(StudioSkeletalSmoke PROPERTIES TIMEOUT 200 RUN_SERIAL TRUE LABELS "gpu;editor;animation")
endif()

if(BUILD_TESTING AND E999_RUBY)
 add_test(NAME GraphicsRubyTests COMMAND "${E999_RUBY}" "${CMAKE_CURRENT_SOURCE_DIR}/Tests/GraphicsRubyTests.rb")
 add_test(NAME CharacterRubyTests COMMAND "${E999_RUBY}" "${CMAKE_CURRENT_SOURCE_DIR}/Tests/CharacterRubyTests.rb")
endif()

if(BUILD_TESTING AND TARGET Editor)
 add_test(NAME StudioCharacterLabSmoke COMMAND Editor --studio-smoke --character-lab-smoke "${CMAKE_CURRENT_SOURCE_DIR}/Assets/SkeletalDemo/Skeletal.e999project")
 set_tests_properties(StudioCharacterLabSmoke PROPERTIES TIMEOUT 200 RUN_SERIAL TRUE LABELS "gpu;editor;animation")
endif()

add_custom_target(GameplayAdvancedDemo ALL COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/Assets/GameplayAdvancedDemo" "$<TARGET_FILE_DIR:Editor>/Assets/GameplayAdvancedDemo" VERBATIM)
add_dependencies(Editor GameplayAdvancedDemo)
if(BUILD_TESTING)
 add_executable(GameplayRuntimeTests Tests/GameplayRuntimeTests.cpp)
 target_sources(GameplayRuntimeTests PRIVATE Engine/core/GameRuntime.manifest)
 target_link_libraries(GameplayRuntimeTests PRIVATE EngineRuntime)
 add_dependencies(GameplayRuntimeTests StudioAssets CubeShader)
 if(TARGET RubyRuntime)
  add_dependencies(GameplayRuntimeTests RubyRuntime)
 endif()
 set_property(SOURCE Tests/GameplayRuntimeTests.cpp APPEND PROPERTY OBJECT_DEPENDS "${engine_headers}")
 add_test(NAME GameplayRuntimeTests COMMAND GameplayRuntimeTests "${CMAKE_CURRENT_SOURCE_DIR}/Assets/GameplayAdvancedDemo/Gameplay.e999project")
 # 2D platformer template played with scripted input to the goal flag (no raster renderer in a 2D scene).
 add_executable(Platformer2DPlayTests Tests/Platformer2DPlayTests.cpp)
 target_sources(Platformer2DPlayTests PRIVATE Engine/core/GameRuntime.manifest)
 target_link_libraries(Platformer2DPlayTests PRIVATE EngineRuntime)
 add_dependencies(Platformer2DPlayTests StudioAssets CubeShader)
 if(TARGET RubyRuntime)
  add_dependencies(Platformer2DPlayTests RubyRuntime)
 endif()
 set_property(SOURCE Tests/Platformer2DPlayTests.cpp APPEND PROPERTY OBJECT_DEPENDS "${engine_headers}")
 add_test(NAME Platformer2DPlayTests COMMAND Platformer2DPlayTests "${CMAKE_CURRENT_SOURCE_DIR}/Assets/Platformer2D/Platformer2D.e999project")
 set_tests_properties(Platformer2DPlayTests PROPERTIES TIMEOUT 180 LABELS "gpu;2d" RUN_SERIAL TRUE)
 add_executable(ScriptBreakpointTests Tests/ScriptBreakpointTests.cpp)
 target_sources(ScriptBreakpointTests PRIVATE Engine/core/GameRuntime.manifest)
 target_link_libraries(ScriptBreakpointTests PRIVATE EngineRuntime)
 add_dependencies(ScriptBreakpointTests StudioAssets)
 if(TARGET RubyRuntime)
  add_dependencies(ScriptBreakpointTests RubyRuntime)
 endif()
 add_test(NAME ScriptBreakpointTests COMMAND ScriptBreakpointTests)
 set_tests_properties(ScriptBreakpointTests PROPERTIES TIMEOUT 120)
 add_executable(NativeModuleTests Tests/NativeModuleTests.cpp)
 target_sources(NativeModuleTests PRIVATE Engine/core/GameRuntime.manifest)
 target_link_libraries(NativeModuleTests PRIVATE EngineRuntime)
 add_dependencies(NativeModuleTests StudioAssets EngineSdk)
 if(TARGET RubyRuntime)
  add_dependencies(NativeModuleTests RubyRuntime)
 endif()
 add_test(NAME NativeModuleTests COMMAND NativeModuleTests)
 set_tests_properties(NativeModuleTests PROPERTIES TIMEOUT 300)
 add_executable(DiscordPresenceTests Tests/DiscordPresenceTests.cpp Engine/core/DiscordPresence.cpp)
 target_include_directories(DiscordPresenceTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
 target_compile_features(DiscordPresenceTests PRIVATE cxx_std_17)
 add_test(NAME DiscordPresenceTests COMMAND DiscordPresenceTests)
 set_tests_properties(DiscordPresenceTests PROPERTIES TIMEOUT 60)
 set_tests_properties(GameplayRuntimeTests PROPERTIES TIMEOUT 120 RUN_SERIAL TRUE)
 add_executable(RubyProtocolScaleTests Tests/RubyProtocolScaleTests.cpp)
 target_link_libraries(RubyProtocolScaleTests PRIVATE EngineRuntime)
 add_dependencies(RubyProtocolScaleTests StudioAssets)
 if(TARGET RubyRuntime)
  add_dependencies(RubyProtocolScaleTests RubyRuntime)
 endif()
 add_test(NAME RubyProtocolScaleTests COMMAND RubyProtocolScaleTests)
 set_tests_properties(RubyProtocolScaleTests PROPERTIES TIMEOUT 180)
 add_executable(CollabTests Tests/CollabTests.cpp)
 target_link_libraries(CollabTests PRIVATE Collab)
 target_compile_options(CollabTests PRIVATE /utf-8)
 add_test(NAME CollabTests COMMAND CollabTests)
 set_tests_properties(CollabTests PROPERTIES TIMEOUT 300)
 add_executable(NetworkTests Tests/NetworkTests.cpp)
 target_link_libraries(NetworkTests PRIVATE EngineRuntime)
 add_dependencies(NetworkTests StudioAssets)
 if(TARGET RubyRuntime)
  add_dependencies(NetworkTests RubyRuntime)
 endif()
 add_test(NAME NetworkTests COMMAND NetworkTests)
 set_tests_properties(NetworkTests PROPERTIES TIMEOUT 300 LABELS gameplay)
 if(E999_RUBY)
  add_test(NAME GameplayRubyTests COMMAND "${E999_RUBY}" "${CMAKE_CURRENT_SOURCE_DIR}/Tests/GameplayRubyTests.rb")
  add_test(NAME ScriptGuideTests COMMAND "${E999_RUBY}" "${CMAKE_CURRENT_SOURCE_DIR}/Tests/ScriptGuideTests.rb")
  add_test(NAME RasterShaderListTests COMMAND "${E999_RUBY}" "${CMAKE_CURRENT_SOURCE_DIR}/Tests/RasterShaderListTests.rb")
  add_test(NAME ScriptUsabilityRubyTests COMMAND "${E999_RUBY}" "${CMAKE_CURRENT_SOURCE_DIR}/Tests/ScriptUsabilityRubyTests.rb")
  add_test(NAME GameUiRubyTests COMMAND "${E999_RUBY}" "${CMAKE_CURRENT_SOURCE_DIR}/Tests/GameUiRubyTests.rb")
 endif()
 add_test(NAME AdvancedSkeletonTests COMMAND SkeletonTests "${CMAKE_CURRENT_SOURCE_DIR}/Assets/GameplayAdvancedDemo/Mannequin.glb" --advanced)
 set_tests_properties(AdvancedSkeletonTests PROPERTIES TIMEOUT 120 RUN_SERIAL TRUE)
 if(E999_EDITOR_QT)
  add_test(NAME StudioAdvancedGameplaySmoke COMMAND Editor --studio-smoke "${CMAKE_CURRENT_SOURCE_DIR}/Assets/GameplayAdvancedDemo/Gameplay.e999project")
  set_tests_properties(StudioAdvancedGameplaySmoke PROPERTIES TIMEOUT 200 RUN_SERIAL TRUE LABELS "gpu;editor;gameplay")
 endif()
endif()

if(BUILD_TESTING AND E999_EDITOR_QT)
 add_test(NAME StudioAdvancedCharacterLabSmoke COMMAND Editor --studio-smoke --character-lab-smoke --advanced-character-lab "${CMAKE_CURRENT_SOURCE_DIR}/Assets/GameplayAdvancedDemo/Gameplay.e999project")
 set_tests_properties(StudioAdvancedCharacterLabSmoke PROPERTIES TIMEOUT 200 RUN_SERIAL TRUE LABELS "gpu;editor;animation")
endif()

set(E999_STREAMLINE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/out/deps/Streamline-2.14.1")
set(E999_DLSS_RUNTIME sl.interposer.dll sl.common.dll sl.dlss.dll sl.dlss_d.dll sl.dlss_g.dll sl.reflex.dll sl.pcl.dll nvngx_dlss.dll nvngx_dlssd.dll nvngx_dlssg.dll nvngx_dlss.license.txt reflex.license.txt)
add_custom_target(DlssRuntime ALL)
foreach(file IN LISTS E999_DLSS_RUNTIME)
 add_custom_command(TARGET DlssRuntime POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_if_different "${E999_STREAMLINE_ROOT}/bin/x64/${file}" "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/${file}")
endforeach()
add_custom_command(TARGET DlssRuntime POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_if_different "${E999_STREAMLINE_ROOT}/../RTXDI-3.1.0/Libraries/Rtxdi/LICENSE.txt" "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/rtxdi.license.txt")
add_dependencies(Editor DlssRuntime)
add_custom_command(TARGET DlssRuntime POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_if_different "${E999_STREAMLINE_ROOT}/LICENSE.txt" "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/sl.license.txt")
add_dependencies(Engine DlssRuntime)

if(TARGET RtBenchmark)
 add_dependencies(RtBenchmark DlssRuntime)
endif()
foreach(dlss_test_target IN ITEMS RtBenchmark RenderBenchmark)
 if(TARGET ${dlss_test_target})
  target_include_directories(${dlss_test_target} PRIVATE "${E999_STREAMLINE_ROOT}/include")
  target_link_libraries(${dlss_test_target} PRIVATE wintrust)
 endif()
endforeach()

add_custom_target(RtDlssDemo ALL COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/Assets/RtDlssDemo" "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/Assets/RtDlssDemo")
add_dependencies(Editor RtDlssDemo)
if(BUILD_TESTING AND E999_EDITOR_QT)
 add_test(NAME StudioRtDlssSmoke COMMAND Editor --studio-smoke --rt-dlss-smoke "${CMAKE_CURRENT_SOURCE_DIR}/Assets/RtDlssDemo/Gallery.e999project")
 set_tests_properties(StudioRtDlssSmoke PROPERTIES TIMEOUT 180 RUN_SERIAL TRUE LABELS "gpu;editor;dlss" SKIP_RETURN_CODE 77)
endif()

if(E999_EDITOR_QT)
 target_sources(Editor PRIVATE Editor/qt/scene/ViewportDropTarget.cpp Editor/qt/scene/ViewportDropTarget.h)
 target_link_libraries(Editor PRIVATE ole32 shell32)
endif()

set_property(SOURCE Editor/qt/scene/ViewportDropTarget.cpp APPEND PROPERTY OBJECT_DEPENDS "${engine_headers};${CMAKE_CURRENT_SOURCE_DIR}/Editor/qt/scene/ViewportDropTarget.h")

# MSVC localized include output can miss transitive Qt editor header dependencies.
file(GLOB_RECURSE studio_headers CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/Editor/qt/*.h")
if(TARGET Editor)
 get_target_property(studio_sources Editor SOURCES)
 foreach(studio_source IN LISTS studio_sources)
  if(studio_source MATCHES "\\.cpp$")
   set_property(SOURCE "${studio_source}" APPEND PROPERTY OBJECT_DEPENDS "${studio_headers}")
  endif()
 endforeach()
endif()

if(BUILD_TESTING AND E999_EDITOR_QT)
 add_test(NAME StudioRtPreviewSmoke COMMAND Editor --studio-smoke --rt-preview-smoke "${CMAKE_CURRENT_SOURCE_DIR}/Assets/RtDlssDemo/Gallery.e999project")
 set_tests_properties(StudioRtPreviewSmoke PROPERTIES TIMEOUT 180 RUN_SERIAL TRUE LABELS "gpu;editor;dlss" SKIP_RETURN_CODE 77)
endif()

set(E999_NRD_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/out/deps/NRD-4.17.3")
if(CMAKE_BUILD_TYPE STREQUAL "Debug")
 set(E999_NRD_LIBRARY "${E999_NRD_ROOT}/_Bin-Debug/NRD.lib")
 set(E999_NRD_BUILD "${CMAKE_CURRENT_SOURCE_DIR}/out/build/nrd-4.17.3-debug")
else()
 set(E999_NRD_LIBRARY "${E999_NRD_ROOT}/_Bin/NRD.lib")
 set(E999_NRD_BUILD "${CMAKE_CURRENT_SOURCE_DIR}/out/build/nrd-4.17.3")
endif()
file(GLOB_RECURSE E999_SHADERMAKE_BLOB "${E999_NRD_BUILD}/*ShaderMakeBlob.lib")
if(NOT EXISTS "${E999_NRD_LIBRARY}" OR NOT E999_SHADERMAKE_BLOB)
 message(FATAL_ERROR "Build the pinned NRD SDK with Tools/FetchNRD.ps1 -Configuration ${CMAKE_BUILD_TYPE} first.")
endif()
list(GET E999_SHADERMAKE_BLOB 0 E999_SHADERMAKE_BLOB)
foreach(nrd_target IN ITEMS EngineRuntime)
 if(TARGET ${nrd_target})
  target_include_directories(${nrd_target} PRIVATE "${E999_NRD_ROOT}/Include")
  target_link_libraries(${nrd_target} PUBLIC "${E999_NRD_LIBRARY}" "${E999_SHADERMAKE_BLOB}")
 endif()
endforeach()

add_custom_command(TARGET DlssRuntime POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_if_different "${E999_NRD_ROOT}/LICENSE.txt" "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/nrd.license.txt")

e999_dxr_shader(-I "${E999_NTC_HEADERS}" -I "${E999_RTXDI_INCLUDE}" -I "${E999_NRD_ROOT}/Shaders" -nologo -T cs_6_5 -E RegirMain "${CMAKE_CURRENT_SOURCE_DIR}/Shaders/RayTracing/PureRt.hlsl" -Fo "$<TARGET_FILE_DIR:Engine>/Shaders/PureRtReGir.cso")

foreach(pt_stage IN ITEMS Initial Temporal Spatial Final)
 e999_dxr_shader(-I "${E999_NTC_HEADERS}" -I "${E999_RTXDI_INCLUDE}" -I "${E999_NRD_ROOT}/Shaders" -D E999_RESTIR_PT_SHADER=1 -HV 2021 -enable-16bit-types -nologo -T cs_6_5 -E "Pt${pt_stage}Main" "${CMAKE_CURRENT_SOURCE_DIR}/Shaders/RayTracing/PureRt.hlsl" -Fo "$<TARGET_FILE_DIR:Engine>/Shaders/PureRtPt${pt_stage}.cso")
endforeach()

set(E999_NVAPI_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/out/deps/NVAPI-RTXMG")
if(NOT EXISTS "${E999_NVAPI_ROOT}/amd64/nvapi64.lib" OR NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/out/deps/RTXMG-2.1.0/LICENSE.txt")
 message(FATAL_ERROR "Fetch pinned MegaGeometry dependencies with Tools/FetchRTXMG.ps1 first.")
endif()
set(E999_OMM_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/out/deps/OMM-1.9.2/sdk")
if(NOT EXISTS "${E999_OMM_ROOT}/lib/omm-lib.lib" OR NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/out/deps/OMM-1.9.2/LICENSE.txt")
 message(FATAL_ERROR "Fetch pinned OMM 1.9.2 dependencies with Tools/FetchOMM.ps1 first.")
endif()
add_custom_command(TARGET DlssRuntime POST_BUILD
 COMMAND ${CMAKE_COMMAND} -E copy_if_different "${E999_OMM_ROOT}/bin/omm-lib.dll" "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/omm-lib.dll"
 COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/out/deps/OMM-1.9.2/LICENSE.txt" "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/omm.license.txt")
foreach(nv_target IN ITEMS EngineRuntime)
 if(TARGET ${nv_target})
  target_sources(${nv_target} PRIVATE Engine/renderer/D3D12/D3D12Ser.cpp Engine/renderer/D3D12/D3D12Omm.cpp
    Engine/renderer/D3D12/D3D12Lss.cpp)
  target_include_directories(${nv_target} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/out/deps/OMM-1.9.2/sdk/include")
  target_link_libraries(${nv_target} PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/out/deps/OMM-1.9.2/sdk/lib/omm-lib.lib" delayimp)
  target_link_options(${nv_target} INTERFACE /DELAYLOAD:omm-lib.dll)
  target_include_directories(${nv_target} PRIVATE "${E999_NVAPI_ROOT}")
  target_link_libraries(${nv_target} PUBLIC "${E999_NVAPI_ROOT}/amd64/nvapi64.lib")
 endif()
endforeach()
if(BUILD_TESTING)
 set(E999_OMM_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/out/deps/OMM-1.9.2/sdk")
 if(EXISTS "${E999_OMM_ROOT}/lib/omm-lib.lib")
  add_executable(OmmBackendTests Tests/OmmBackendTests.cpp)
  target_include_directories(OmmBackendTests PRIVATE "${E999_NVAPI_ROOT}" "${E999_OMM_ROOT}/include")
  target_link_libraries(OmmBackendTests PRIVATE EngineRuntime "${E999_OMM_ROOT}/lib/omm-lib.lib")
  add_custom_command(TARGET OmmBackendTests POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_if_different "${E999_OMM_ROOT}/bin/omm-lib.dll" "$<TARGET_FILE_DIR:OmmBackendTests>/omm-lib.dll")
  add_test(NAME OmmBackendTests COMMAND OmmBackendTests)
  set_tests_properties(OmmBackendTests PROPERTIES TIMEOUT 180 LABELS gpu RUN_SERIAL TRUE SKIP_RETURN_CODE 77)
  add_executable(OmmTests Tests/OmmTests.cpp)
  target_include_directories(OmmTests PRIVATE "${E999_NVAPI_ROOT}")
  target_link_libraries(OmmTests PRIVATE EngineRuntime d3dcompiler)
  add_dependencies(OmmTests OmmBackendTests)
  # Full GPU-based validation of the ~800 KB SER/OMM path-tracing shaders exceeds the 3600 s limit since the
  # 2026-10-16 shader growth; CTest uses the debug layer (--quick). Run the exe without --quick for full GBV.
  add_test(NAME OmmTests COMMAND OmmTests --quick)
  set_tests_properties(OmmTests PROPERTIES TIMEOUT 3600 LABELS gpu RUN_SERIAL TRUE SKIP_RETURN_CODE 77)
  add_executable(OmmFixtureTests Tests/OmmFixtureTests.cpp)
  target_link_libraries(OmmFixtureTests PRIVATE EngineRuntime)
 endif()
endif()
foreach(ser_variant Base Nrc Sharc)
 if(ser_variant STREQUAL "Nrc" AND DEFINED E999_NRC AND NOT E999_NRC)
  continue()
 endif()
 if(ser_variant STREQUAL "Sharc" AND DEFINED E999_SHARC AND NOT E999_SHARC)
  continue()
 endif()
 if(ser_variant STREQUAL "Base")
  set(ser_name PureRtSer)
  set(ser_defines)
 elseif(ser_variant STREQUAL "Nrc")
  set(ser_name PureRtNrcSer)
  set(ser_defines -D E999_NRC_SHADER=1 -D NRC_QUERY=1)
 else()
  set(ser_name PureRtSharcSer)
  set(ser_defines -D E999_SHARC_SHADER=1 -D SHARC_QUERY=1 -D SHARC_UPDATE=0)
 endif()
 e999_dxr_shader(
  -I "${E999_NTC_HEADERS}" -I "${E999_RTXDI_INCLUDE}" -I "${E999_NRD_ROOT}/Shaders" -I "${E999_NVAPI_ROOT}"
  -I "${CMAKE_CURRENT_SOURCE_DIR}/out/deps/NRC-266125db594e6a5a7c543805eaec451a75bef383/Include"
  -I "${CMAKE_CURRENT_SOURCE_DIR}/out/deps/SHARC-4e21b585/include"
  -D E999_SER_SHADER=1 ${ser_defines} -HV 2021 -enable-16bit-types -nologo -T lib_6_5 -exports SerMain
  "${CMAKE_CURRENT_SOURCE_DIR}/Shaders/RayTracing/PureRt.hlsl" -Fo "$<TARGET_FILE_DIR:Engine>/Shaders/${ser_name}.cso")
endforeach()
e999_dxr_shader(-nologo -T cs_6_5 -E Main "${CMAKE_CURRENT_SOURCE_DIR}/Shaders/RayTracing/RtClusterPack.hlsl" -Fo "$<TARGET_FILE_DIR:Engine>/Shaders/RtClusterPack.cso")

e999_dxr_shader(-I "${E999_NTC_HEADERS}" -I "${E999_RTXDI_INCLUDE}" -I "${E999_NRD_ROOT}/Shaders" -nologo -T cs_6_5 -E MotionBlurMain "${CMAKE_CURRENT_SOURCE_DIR}/Shaders/RayTracing/PureRt.hlsl" -Fo "$<TARGET_FILE_DIR:Engine>/Shaders/PureRtMotionBlur.cso")

add_custom_command(TARGET DlssRuntime POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_if_different "${E999_NVAPI_ROOT}/License.txt" "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/nvapi.license.txt" COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/out/deps/RTXMG-2.1.0/LICENSE.txt" "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/rtxmg.license.txt")

option(E999_NRC "Compile NVIDIA Neural Radiance Cache integration" ON)
set(E999_NRC_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/out/deps/NRC-266125db594e6a5a7c543805eaec451a75bef383")
foreach(nrc_target EngineRuntime)
 if(TARGET ${nrc_target})
  target_sources(${nrc_target} PRIVATE Engine/renderer/D3D12/D3D12Nrc.cpp)
  target_compile_definitions(${nrc_target} PRIVATE E999_NRC=$<BOOL:${E999_NRC}>)
  if(E999_NRC)
   target_include_directories(${nrc_target} PRIVATE "${E999_NRC_ROOT}/Include")
   target_link_libraries(${nrc_target} PUBLIC "${E999_NRC_ROOT}/Lib/NRC_D3D12.lib" delayimp)
   target_link_options(${nrc_target} PUBLIC /DELAYLOAD:NRC_D3D12.dll)
  endif()
 endif()
endforeach()
if(E999_NRC)
 add_custom_command(TARGET DlssRuntime POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_if_different
  "${CMAKE_CURRENT_SOURCE_DIR}/out/deps/RTXGI-2.7.0/LICENSE.md" "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/nrc.license.txt")
 foreach(nrc_pass Update Query Composite)
  if(nrc_pass STREQUAL "Update")
   set(nrc_entry NrcUpdateMain)
   set(nrc_mode NRC_UPDATE=1)
  elseif(nrc_pass STREQUAL "Composite")
   set(nrc_entry NrcCompositeMain)
   set(nrc_mode NRC_QUERY=1)
  else()
   set(nrc_entry Main)
   set(nrc_mode NRC_QUERY=1)
  endif()
  e999_dxr_shader(
   -I "${E999_NTC_HEADERS}" -I "${E999_RTXDI_INCLUDE}" -I "${E999_NRD_ROOT}/Shaders" -I "${E999_NRC_ROOT}/Include"
   -D E999_NRC_SHADER=1 -D "${nrc_mode}" -HV 2021 -enable-16bit-types -nologo -T cs_6_5 -E "${nrc_entry}"
   "${CMAKE_CURRENT_SOURCE_DIR}/Shaders/RayTracing/PureRt.hlsl" -Fo "$<TARGET_FILE_DIR:Engine>/Shaders/PureRtNrc${nrc_pass}.cso")
 endforeach()
 foreach(nrc_dll NRC_D3D12.dll cudart64_12.dll nvrtc-builtins64_128.dll nvrtc64_120_0.dll)
  add_custom_command(TARGET DlssRuntime POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_if_different
   "${E999_NRC_ROOT}/Bin/${nrc_dll}" "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/${nrc_dll}")
 endforeach()
endif()

# Optional shader-only SHaRC; the reference integrator has no SDK dependency.
if(BUILD_TESTING AND E999_NRC)
 add_executable(NrcTests Tests/NrcTests.cpp)
 add_executable(SerTests Tests/SerTests.cpp)
 target_link_libraries(SerTests PRIVATE EngineRuntime d3dcompiler)
 add_dependencies(SerTests DxrShaders DlssRuntime)
 add_test(NAME SerTests COMMAND SerTests --quick) # debug layer; full GBV: run without --quick (see OmmTests)
 set_tests_properties(SerTests PROPERTIES TIMEOUT 3600 LABELS gpu RUN_SERIAL TRUE SKIP_RETURN_CODE 77)
 target_link_libraries(NrcTests PRIVATE EngineRuntime d3dcompiler)
 add_dependencies(NrcTests DxrShaders DlssRuntime)
 add_test(NAME NrcTests COMMAND NrcTests --quick)  # GBV RT PSO exceeded 16 GB after the RT cinema shader (2026-12-02); full GBV: run without --quick
 set_tests_properties(NrcTests PROPERTIES TIMEOUT 7200 LABELS gpu RUN_SERIAL TRUE SKIP_RETURN_CODE 77) # GBV: 3216 s alone (2026-11-10); timed out at 3600 s in a full run.
 if(E999_EDITOR_QT)
  add_test(NAME StudioNrcPreviewSmoke COMMAND Editor --studio-smoke --nrc-preview-smoke "${CMAKE_CURRENT_SOURCE_DIR}/Assets/RtDlssDemo/Gallery.e999project")
  set_tests_properties(StudioNrcPreviewSmoke PROPERTIES TIMEOUT 180 LABELS "gpu;editor" RUN_SERIAL TRUE SKIP_RETURN_CODE 77)
 endif()
endif()
option(E999_SHARC "Compile NVIDIA SHaRC radiance cache" ON)
if(E999_SHARC)
 set(E999_SHARC_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/out/deps/SHARC-4e21b585")
 if(NOT EXISTS "${E999_SHARC_ROOT}/include/SharcCommon.h")
  message(FATAL_ERROR "Pinned SHaRC headers missing. Run Tools/FetchSHARC.ps1 or set E999_SHARC=OFF.")
 endif()
 if(TARGET DxrShaders)
  foreach(sharc_pass Clear Update Resolve Query)
   if(sharc_pass STREQUAL "Query")
    set(sharc_entry Main)
    set(sharc_query 1)
   else()
    set(sharc_entry "Sharc${sharc_pass}Main")
    set(sharc_query 0)
   endif()
   if(sharc_pass STREQUAL "Update")
    set(sharc_update 1)
   else()
    set(sharc_update 0)
   endif()
   e999_dxr_shader(-I "${E999_NTC_HEADERS}" -I "${E999_RTXDI_INCLUDE}" -I "${E999_NRD_ROOT}/Shaders" -I "${E999_SHARC_ROOT}/include"
     -D E999_SHARC_SHADER=1 -D "SHARC_UPDATE=${sharc_update}" -D "SHARC_QUERY=${sharc_query}"
     -HV 2021 -enable-16bit-types -nologo -T cs_6_5 -E "${sharc_entry}"
     "${CMAKE_CURRENT_SOURCE_DIR}/Shaders/RayTracing/PureRt.hlsl" -Fo "$<TARGET_FILE_DIR:Engine>/Shaders/PureRtSharc${sharc_pass}.cso")
  endforeach()
  # Shaders is included by both game and editor packaging. Keep the SDK license
  # here as well, without changing the user's Qt export code.
  add_custom_command(TARGET DxrShaders POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_if_different
   "${E999_SHARC_ROOT}/License.md" "$<TARGET_FILE_DIR:Engine>/Shaders/SHARC.license.txt")
 endif()
endif()
foreach(sharc_target EngineRuntime)
 if(TARGET ${sharc_target})
  target_compile_definitions(${sharc_target} PRIVATE E999_SHARC=$<BOOL:${E999_SHARC}>)
 endif()
endforeach()

if(BUILD_TESTING AND E999_SHARC AND TARGET DxrShaders)
 add_executable(SharcTests Tests/SharcTests.cpp)
 target_link_libraries(SharcTests PRIVATE EngineRuntime d3dcompiler)
 add_dependencies(SharcTests DxrShaders)
 add_test(NAME SharcTests COMMAND SharcTests --quick)
add_executable(RasterShadowCacheTests Tests/RasterShadowCacheTests.cpp)
target_link_libraries(RasterShadowCacheTests PRIVATE EngineRuntime d3dcompiler)
add_dependencies(RasterShadowCacheTests CubeShader)
add_test(NAME RasterShadowCacheTests COMMAND RasterShadowCacheTests)
set_tests_properties(RasterShadowCacheTests PROPERTIES TIMEOUT 600 LABELS gpu RUN_SERIAL TRUE) # debug layer; full GBV compiles the path-tracing PSO for over an hour: run without --quick
 set_tests_properties(SharcTests PROPERTIES TIMEOUT 3600 LABELS gpu RUN_SERIAL TRUE SKIP_RETURN_CODE 77)
endif()

if(BUILD_TESTING AND TARGET Qt6::Widgets)
 add_executable(SharcDockTests Tests/SharcDockTests.cpp Editor/qt/tools/DlssDock.cpp Editor/qt/tools/GraphicsScriptBody.cpp)
 target_include_directories(SharcDockTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
 target_compile_features(SharcDockTests PRIVATE cxx_std_17)
 target_compile_options(SharcDockTests PRIVATE /utf-8)
 target_link_libraries(SharcDockTests PRIVATE EngineRuntime Qt6::Widgets)
 add_dependencies(SharcDockTests Editor)
 add_test(NAME SharcDockTests COMMAND SharcDockTests)
 set_tests_properties(SharcDockTests PROPERTIES TIMEOUT 30)
endif()

if(TARGET DxrShaders)
 e999_dxr_shader(-I "${E999_NTC_HEADERS}" -I "${E999_RTXDI_INCLUDE}" -I "${E999_NRD_ROOT}/Shaders" -nologo -T cs_6_5 -E GiSpatialMain "${CMAKE_CURRENT_SOURCE_DIR}/Shaders/RayTracing/PureRt.hlsl" -Fo "$<TARGET_FILE_DIR:Engine>/Shaders/PureRtGiSpatial.cso")
endif()

if(TARGET DxrShaders)
 e999_dxr_shader(-I "${E999_NTC_HEADERS}" -I "${E999_RTXDI_INCLUDE}" -I "${E999_NRD_ROOT}/Shaders" -D E999_HISTORY_SURFACE_PROBE=1 -D E999_RESTIR_PT_SHADER=1 -HV 2021 -enable-16bit-types -nologo -T cs_6_5 -E HistorySurfaceMain "${CMAKE_CURRENT_SOURCE_DIR}/Shaders/RayTracing/PureRt.hlsl" -Fo "$<TARGET_FILE_DIR:Engine>/Shaders/PureRtHistorySurface.cso")
endif()

if(BUILD_TESTING AND TARGET DxrShaders)
 add_executable(RtMotionTests Tests/RtMotionTests.cpp)
 target_link_libraries(RtMotionTests PRIVATE EngineRuntime d3dcompiler)
 add_dependencies(RtMotionTests DxrShaders)
 add_test(NAME RtMotionTests COMMAND RtMotionTests --quick)  # GBV RT PSO exceeded 16 GB after the RT cinema shader (2026-12-02); full GBV: run without --quick
 set_tests_properties(RtMotionTests PROPERTIES TIMEOUT 3600 LABELS gpu RUN_SERIAL TRUE SKIP_RETURN_CODE 77)
 add_executable(PtMotionTests Tests/PtMotionTests.cpp)
 target_link_libraries(PtMotionTests PRIVATE EngineRuntime d3dcompiler)
 add_dependencies(PtMotionTests DxrShaders DlssRuntime)
 add_test(NAME PtMotionTests COMMAND PtMotionTests --rough --quick) # GBV + ReSTIR PT PSOs exceed 16 GB; full GBV: run without --quick
 # GPU-based validation compiles the temporal/spatial PT pipelines lazily.
 # Cold driver caches need substantially longer than the small render fixture.
 set_tests_properties(PtMotionTests PROPERTIES TIMEOUT 5400 LABELS gpu RUN_SERIAL TRUE SKIP_RETURN_CODE 77)
 add_executable(PtMotionDeformTests Tests/PtMotionTests.cpp)
 target_link_libraries(PtMotionDeformTests PRIVATE EngineRuntime d3dcompiler)
 add_test(NAME PtMotionDeformTests COMMAND PtMotionDeformTests --rough --wind --occlusion --quick) # see PtMotionTests
 set_tests_properties(PtMotionDeformTests PROPERTIES TIMEOUT 5400 LABELS gpu RUN_SERIAL TRUE SKIP_RETURN_CODE 77)
 add_executable(PtMotionKeyTests Tests/PtMotionKeyTests.cpp)
 target_include_directories(PtMotionKeyTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
 target_compile_features(PtMotionKeyTests PRIVATE cxx_std_17)
 add_test(NAME PtMotionKeyTests COMMAND PtMotionKeyTests)
endif()

# The localized MSVC/Ninja include scanner needs the same explicit dependency
# coverage for newly introduced test consumers as for the engine/editor.
if(MSVC AND CMAKE_GENERATOR MATCHES "Ninja")
 target_sources(EngineRuntime PRIVATE Engine/renderer/D3D12/RtSceneLimits.h)
 set_property(SOURCE Engine/renderer/D3D12/D3D12RtRenderer.cpp Engine/renderer/D3D12/D3D12RaytracingScene.cpp APPEND PROPERTY OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/Engine/renderer/D3D12/RtSceneLimits.h")
 foreach(rt_test_source Tests/RtHistoryTests.cpp Tests/SharcTests.cpp Tests/SharcDockTests.cpp Tests/RtMotionTests.cpp Tests/RtMaterialTests.cpp)
  set_property(SOURCE "${rt_test_source}" APPEND PROPERTY OBJECT_DEPENDS "${engine_headers};${CMAKE_CURRENT_SOURCE_DIR}/Engine/renderer/D3D12/RtSceneLimits.h;${CMAKE_CURRENT_SOURCE_DIR}/Editor/qt/tools/DlssDock.h")
 endforeach()
endif()

if(BUILD_TESTING AND TARGET DxrShaders)
 add_executable(RtMaterialTests Tests/RtMaterialTests.cpp)
 target_link_libraries(RtMaterialTests PRIVATE EngineRuntime d3dcompiler)
 add_dependencies(RtMaterialTests DxrShaders)
 add_test(NAME RtMaterialTests COMMAND RtMaterialTests --quick) # GBV + ReSTIR PT PSOs exceed 16 GB; full GBV: run without --quick
 set_tests_properties(RtMaterialTests PROPERTIES TIMEOUT 3600 LABELS gpu RUN_SERIAL TRUE SKIP_RETURN_CODE 77)
 add_executable(CrashReportTests Tests/CrashReportTests.cpp)
 target_link_libraries(CrashReportTests PRIVATE EngineRuntime)
 add_test(NAME CrashReportTests COMMAND CrashReportTests)
 set_tests_properties(CrashReportTests PROPERTIES TIMEOUT 300 LABELS gpu RUN_SERIAL TRUE)
 add_executable(RtManyLightsTests Tests/RtManyLightsTests.cpp)
 target_link_libraries(RtManyLightsTests PRIVATE EngineRuntime d3dcompiler)
 add_dependencies(RtManyLightsTests DxrShaders)
 add_test(NAME RtManyLightsTests COMMAND RtManyLightsTests --quick)  # GBV RT PSO exceeded 16 GB after the RT cinema shader (2026-12-02); full GBV: run without --quick
 set_tests_properties(RtManyLightsTests PROPERTIES TIMEOUT 3600 LABELS gpu RUN_SERIAL TRUE SKIP_RETURN_CODE 77)
 # Debug layer only: also covers the ReSTIR PT light-grid case, whose GPU validation exceeds an hour.
 add_test(NAME RtManyLightsQuickTests COMMAND RtManyLightsTests --quick)
 set_tests_properties(RtManyLightsQuickTests PROPERTIES TIMEOUT 900 LABELS gpu RUN_SERIAL TRUE SKIP_RETURN_CODE 77)
add_executable(TextureCookingTests Tests/TextureCookingTests.cpp)
target_link_libraries(TextureCookingTests PRIVATE EngineRuntime DirectXTex d3dcompiler)
add_dependencies(TextureCookingTests DxrShaders)
add_test(NAME TextureCookingTests COMMAND TextureCookingTests)
set_tests_properties(TextureCookingTests PROPERTIES TIMEOUT 600 LABELS gpu RUN_SERIAL TRUE)
add_executable(ParticleTests Tests/ParticleTests.cpp)
target_link_libraries(ParticleTests PRIVATE EngineRuntime d3dcompiler)
add_dependencies(ParticleTests DxrShaders PhysXGpuRuntime)
add_test(NAME ParticleTests COMMAND ParticleTests --quick) # GBV RT PSO exceeded 16 GB after the RT cinema shader (2026-12-02); full GBV: run without --quick
set_tests_properties(ParticleTests PROPERTIES TIMEOUT 3600 LABELS gpu RUN_SERIAL TRUE SKIP_RETURN_CODE 77)
add_executable(RtMaterialMapsTests Tests/RtMaterialMapsTests.cpp)
target_link_libraries(RtMaterialMapsTests PRIVATE EngineRuntime d3dcompiler)
add_dependencies(RtMaterialMapsTests DxrShaders)
add_test(NAME RtMaterialMapsTests COMMAND RtMaterialMapsTests --quick)  # GBV RT PSO exceeded 16 GB after the RT cinema shader (2026-12-02); full GBV: run without --quick
set_tests_properties(RtMaterialMapsTests PROPERTIES TIMEOUT 3600 LABELS gpu RUN_SERIAL TRUE SKIP_RETURN_CODE 77)
add_executable(RtHdrTests Tests/RtHdrTests.cpp)
target_link_libraries(RtHdrTests PRIVATE EngineRuntime d3dcompiler)
add_dependencies(RtHdrTests DxrShaders CubeShader)
add_test(NAME RtHdrTests COMMAND RtHdrTests)
set_tests_properties(RtHdrTests PROPERTIES TIMEOUT 900 LABELS gpu RUN_SERIAL TRUE SKIP_RETURN_CODE 77)
add_executable(NavMeshTests Tests/NavMeshTests.cpp)
target_link_libraries(NavMeshTests PRIVATE EngineRuntime)
add_test(NAME NavMeshTests COMMAND NavMeshTests)
set_tests_properties(NavMeshTests PROPERTIES TIMEOUT 120)
add_executable(TangentGpuTests Tests/TangentGpuTests.cpp)
target_link_libraries(TangentGpuTests PRIVATE EngineRuntime d3dcompiler)
add_dependencies(TangentGpuTests DxrShaders CubeShader)
add_test(NAME TangentGpuTests COMMAND TangentGpuTests --quick)
set_tests_properties(TangentGpuTests PROPERTIES TIMEOUT 600 LABELS gpu RUN_SERIAL TRUE)
add_executable(NavRuntimeTests Tests/NavRuntimeTests.cpp)
target_link_libraries(NavRuntimeTests PRIVATE EngineRuntime)
add_test(NAME NavRuntimeTests COMMAND NavRuntimeTests --cpu-physics)
set_tests_properties(NavRuntimeTests PROPERTIES TIMEOUT 300 RUN_SERIAL TRUE)
add_executable(ExrTests Tests/ExrTests.cpp)
target_link_libraries(ExrTests PRIVATE EngineRuntime)
target_include_directories(ExrTests PRIVATE "${E999_TINYEXR_ROOT}")
add_test(NAME ExrTests COMMAND ExrTests)
set_tests_properties(ExrTests PROPERTIES TIMEOUT 120)
add_executable(HugeMapBench Tools/HugeMapBench.cpp)
target_link_libraries(HugeMapBench PRIVATE EngineRuntime)
add_executable(BodySheet Tools/BodySheet.cpp)
target_link_libraries(BodySheet PRIVATE EngineRuntime)
add_executable(HumanBodyTests Tests/HumanBodyTests.cpp)
target_link_libraries(HumanBodyTests PRIVATE EngineRuntime)
add_test(NAME HumanBodyTests COMMAND HumanBodyTests)
set_tests_properties(HumanBodyTests PROPERTIES TIMEOUT 300)
add_executable(MaterialGraphTests Tests/MaterialGraphTests.cpp)
target_link_libraries(MaterialGraphTests PRIVATE EngineRuntime)
add_test(NAME MaterialGraphTests COMMAND MaterialGraphTests)
set_tests_properties(MaterialGraphTests PROPERTIES TIMEOUT 300)
# Diagnostic (not a CTest): first ReSTIR PT frame time / memory by validation mode (off|debug|guarded|unguarded|none).
add_executable(PtGbvProbe Tests/PtGbvProbe.cpp)
target_link_libraries(PtGbvProbe PRIVATE EngineRuntime d3dcompiler psapi)
add_dependencies(PtGbvProbe DxrShaders)
add_executable(MaterialGraphSceneTests Tests/MaterialGraphSceneTests.cpp)
target_link_libraries(MaterialGraphSceneTests PRIVATE EngineRuntime d3dcompiler)
add_dependencies(MaterialGraphSceneTests DxrShaders CubeShader)
add_test(NAME MaterialGraphSceneTests COMMAND MaterialGraphSceneTests)
set_tests_properties(MaterialGraphSceneTests PROPERTIES TIMEOUT 900 LABELS gpu RUN_SERIAL TRUE)
add_executable(RtClusterLodTests Tests/RtClusterLodTests.cpp)
target_link_libraries(RtClusterLodTests PRIVATE EngineRuntime d3dcompiler)
add_dependencies(RtClusterLodTests DxrShaders)
add_test(NAME RtClusterLodTests COMMAND RtClusterLodTests --quick)  # GBV RT PSO exceeded 16 GB after the RT cinema shader (2026-12-02); full GBV: run without --quick
set_tests_properties(RtClusterLodTests PROPERTIES TIMEOUT 3600 LABELS gpu RUN_SERIAL TRUE SKIP_RETURN_CODE 77)
add_executable(RtDecalTests Tests/RtDecalTests.cpp)
target_link_libraries(RtDecalTests PRIVATE EngineRuntime d3dcompiler)
add_dependencies(RtDecalTests DxrShaders)
add_test(NAME RtDecalTests COMMAND RtDecalTests --quick)  # GBV RT PSO exceeded 16 GB after the RT cinema shader (2026-12-02); full GBV: run without --quick
set_tests_properties(RtDecalTests PROPERTIES TIMEOUT 3600 LABELS gpu RUN_SERIAL TRUE SKIP_RETURN_CODE 77)
if(TARGET NeuralShadingRuntime)
    add_executable(RtNeuralShadingTests Tests/RtNeuralShadingTests.cpp)
    target_link_libraries(RtNeuralShadingTests PRIVATE EngineRuntime d3dcompiler)
    add_dependencies(RtNeuralShadingTests DxrShaders CubeShader)
    add_test(NAME RtNeuralShadingTests COMMAND RtNeuralShadingTests)
    set_tests_properties(RtNeuralShadingTests PROPERTIES TIMEOUT 900 LABELS gpu RUN_SERIAL TRUE SKIP_RETURN_CODE 77)
endif()
# Capability report for other GPUs (Tools/GpuCompatibility.ps1); a tool, not a CTest test.
add_executable(GpuCompatibilityReport Tests/GpuCompatibilityReport.cpp)
target_link_libraries(GpuCompatibilityReport PRIVATE EngineRuntime d3dcompiler)
target_include_directories(GpuCompatibilityReport PRIVATE "${E999_NVAPI_ROOT}")
add_dependencies(GpuCompatibilityReport DxrShaders StudioAssets)
if(TARGET nvflow)
    add_dependencies(GpuCompatibilityReport nvflow nvflowext)
endif()
add_executable(D3D11BackendTests Tests/D3D11BackendTests.cpp)
target_link_libraries(D3D11BackendTests PRIVATE EngineRuntime d3dcompiler)
if(TARGET RasterShaders)
 add_dependencies(D3D11BackendTests RasterShaders)
endif()
add_test(NAME D3D11BackendTests COMMAND D3D11BackendTests)
set_tests_properties(D3D11BackendTests PROPERTIES TIMEOUT 300 LABELS gpu RUN_SERIAL TRUE)
add_executable(D3D11RenderTests Tests/D3D11RenderTests.cpp)
target_link_libraries(D3D11RenderTests PRIVATE EngineRuntime d3dcompiler)
if(TARGET RasterShaders)
 add_dependencies(D3D11RenderTests RasterShaders)
endif()
add_test(NAME D3D11RenderTests COMMAND D3D11RenderTests)
set_tests_properties(D3D11RenderTests PROPERTIES TIMEOUT 300 LABELS gpu RUN_SERIAL TRUE)
add_executable(HybridRasterTests Tests/HybridRasterTests.cpp)
target_link_libraries(HybridRasterTests PRIVATE EngineRuntime d3dcompiler)
if(TARGET RasterShaders)
 add_dependencies(HybridRasterTests RasterShaders)
endif()
add_test(NAME HybridRasterTests COMMAND HybridRasterTests)
set_tests_properties(HybridRasterTests PROPERTIES TIMEOUT 300 LABELS gpu RUN_SERIAL TRUE)
add_executable(Render2DTests Tests/Render2DTests.cpp)
target_link_libraries(Render2DTests PRIVATE EngineRuntime d3dcompiler)
if(TARGET RasterShaders)
 add_dependencies(Render2DTests RasterShaders)
endif()
add_dependencies(Render2DTests CubeShader)
add_test(NAME Render2DTests COMMAND Render2DTests "${CMAKE_CURRENT_SOURCE_DIR}/Assets/Platformer2D/Platformer2D.e999project")
add_test(NAME Platformer2DRun COMMAND Engine --project "${CMAKE_CURRENT_SOURCE_DIR}/Assets/Platformer2D/Platformer2D.e999project" --capture "${CMAKE_CURRENT_BINARY_DIR}/Platformer2DRun.png" --capture-seconds 2)
set_tests_properties(Platformer2DRun PROPERTIES TIMEOUT 200 LABELS "gpu;2d" RUN_SERIAL TRUE)
set_tests_properties(Render2DTests PROPERTIES TIMEOUT 300 LABELS gpu RUN_SERIAL TRUE)
add_executable(RasterMaterialMapsTests Tests/RasterMaterialMapsTests.cpp)
target_link_libraries(RasterMaterialMapsTests PRIVATE EngineRuntime d3dcompiler)
add_dependencies(RasterMaterialMapsTests CubeShader DxrShaders)
add_test(NAME RasterMaterialMapsTests COMMAND RasterMaterialMapsTests)
set_tests_properties(RasterMaterialMapsTests PROPERTIES TIMEOUT 600 LABELS gpu RUN_SERIAL TRUE)
add_executable(SkyEnvironmentTests Tests/SkyEnvironmentTests.cpp)
target_link_libraries(SkyEnvironmentTests PRIVATE EngineRuntime d3dcompiler)
add_dependencies(SkyEnvironmentTests CubeShader DxrShaders)
add_test(NAME SkyEnvironmentTests COMMAND SkyEnvironmentTests)
set_tests_properties(SkyEnvironmentTests PROPERTIES TIMEOUT 600 LABELS gpu RUN_SERIAL TRUE)
# Diagnostic: gallery noise images / score (not a CTest test).
add_executable(NoiseProbe Tests/NoiseProbe.cpp)
target_link_libraries(NoiseProbe PRIVATE EngineRuntime DirectXTex d3dcompiler)
add_dependencies(NoiseProbe CubeShader DxrShaders DlssRuntime)
# Large-level benchmark (Tools/LevelBenchmark.cpp): free test levels converted to E999 (out/testassets).
add_executable(LevelBenchmark Tools/LevelBenchmark.cpp)
target_link_libraries(LevelBenchmark PRIVATE EngineRuntime DirectXTex d3dcompiler)
target_compile_definitions(LevelBenchmark PRIVATE UNICODE _UNICODE)
add_dependencies(LevelBenchmark CubeShader DxrShaders DlssRuntime)
add_executable(BakedLightingTests Tests/BakedLightingTests.cpp)
target_link_libraries(BakedLightingTests PRIVATE EngineRuntime d3dcompiler)
add_dependencies(BakedLightingTests CubeShader DxrShaders)
add_test(NAME BakedLightingTests COMMAND BakedLightingTests)
set_tests_properties(BakedLightingTests PROPERTIES TIMEOUT 900 LABELS gpu RUN_SERIAL TRUE)
add_executable(RtMaterialLobesTests Tests/RtMaterialLobesTests.cpp)
target_link_libraries(RtMaterialLobesTests PRIVATE EngineRuntime d3dcompiler)
add_dependencies(RtMaterialLobesTests DxrShaders)
# Full GPU-based validation is opt-in (run RtMaterialLobesTests without --quick); with the fluid RT code its GBV PSO time exceeded 1 h.
add_test(NAME RtMaterialLobesTests COMMAND RtMaterialLobesTests --quick)
set_tests_properties(RtMaterialLobesTests PROPERTIES TIMEOUT 3600 LABELS gpu RUN_SERIAL TRUE SKIP_RETURN_CODE 77)
add_executable(AutoQualityTests Tests/AutoQualityTests.cpp)
target_link_libraries(AutoQualityTests PRIVATE EngineRuntime)
add_test(NAME AutoQualityTests COMMAND AutoQualityTests)
set_tests_properties(AutoQualityTests PROPERTIES TIMEOUT 30)
add_executable(WindowInputTests Tests/WindowInputTests.cpp)
target_link_libraries(WindowInputTests PRIVATE EngineRuntime)
add_test(NAME WindowInputTests COMMAND WindowInputTests)
set_tests_properties(WindowInputTests PROPERTIES TIMEOUT 30)
add_executable(GameUiTests Tests/GameUiTests.cpp)
target_link_libraries(GameUiTests PRIVATE EngineRuntime)
add_test(NAME GameUiTests COMMAND GameUiTests)
set_tests_properties(GameUiTests PROPERTIES TIMEOUT 300 LABELS gpu RUN_SERIAL TRUE)
add_executable(RtAtmosphereTests Tests/RtAtmosphereTests.cpp)
target_link_libraries(RtAtmosphereTests PRIVATE EngineRuntime d3dcompiler)
add_dependencies(RtAtmosphereTests DxrShaders)
add_test(NAME RtAtmosphereTests COMMAND RtAtmosphereTests --quick) # GBV RT PSO exceeded 16 GB after the RT cinema shader (2026-12-02); full GBV: run without --quick
set_tests_properties(RtAtmosphereTests PROPERTIES TIMEOUT 3600 LABELS gpu RUN_SERIAL TRUE SKIP_RETURN_CODE 77)
add_executable(TerrainTests Tests/TerrainTests.cpp)
target_link_libraries(TerrainTests PRIVATE EngineRuntime d3dcompiler)
add_dependencies(TerrainTests DxrShaders PhysXGpuRuntime)
add_test(NAME TerrainTests COMMAND TerrainTests --quick)  # GBV RT PSO exceeded 16 GB after the RT cinema shader (2026-12-02); full GBV: run without --quick
set_tests_properties(TerrainTests PROPERTIES TIMEOUT 3600 LABELS gpu RUN_SERIAL TRUE SKIP_RETURN_CODE 77)
add_executable(RtPostTests Tests/RtPostTests.cpp)
target_link_libraries(RtPostTests PRIVATE EngineRuntime d3dcompiler)
add_dependencies(RtPostTests DxrShaders)
add_test(NAME RtPostTests COMMAND RtPostTests --quick) # debug layer, 7 s. Full GBV (run without --quick) builds the whole RT PSO: over 1500 s at 1.2.3 HEAD too, timed out at 1800 s.
set_tests_properties(RtPostTests PROPERTIES TIMEOUT 600 LABELS gpu RUN_SERIAL TRUE SKIP_RETURN_CODE 77)
add_executable(AudioFormatTests Tests/AudioFormatTests.cpp)
target_link_libraries(AudioFormatTests PRIVATE EngineRuntime)
add_test(NAME AudioFormatTests COMMAND AudioFormatTests "${CMAKE_CURRENT_SOURCE_DIR}/Tests/Assets/Tone440.ogg")
set_tests_properties(AudioFormatTests PROPERTIES TIMEOUT 60)
add_executable(TextureStreamingTests Tests/TextureStreamingTests.cpp)
target_link_libraries(TextureStreamingTests PRIVATE EngineRuntime DirectXTex d3dcompiler)
add_dependencies(TextureStreamingTests DxrShaders)
add_test(NAME TextureStreamingTests COMMAND TextureStreamingTests)
set_tests_properties(TextureStreamingTests PROPERTIES TIMEOUT 300 LABELS gpu RUN_SERIAL TRUE)
add_executable(RtManyObjectsTests Tests/RtManyObjectsTests.cpp)
target_link_libraries(RtManyObjectsTests PRIVATE EngineRuntime d3dcompiler)
add_dependencies(RtManyObjectsTests DxrShaders)
add_test(NAME RtManyObjectsTests COMMAND RtManyObjectsTests --quick) # GBV RT PSO exceeded 16 GB after the RT cinema shader (2026-12-02); full GBV: run without --quick
set_tests_properties(RtManyObjectsTests PROPERTIES TIMEOUT 3600 LABELS gpu RUN_SERIAL TRUE SKIP_RETURN_CODE 77)
endif()

target_sources(GameLauncher PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/Version.rc")
target_sources(GameExporter PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/Version.rc")
target_sources(EditorSetup PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/Version.rc")
set_property(SOURCE Editor/qt/QtMain.cpp APPEND PROPERTY OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/Engine/core/BuildVersion.h")

add_executable(EyeConverter Tools/AnatomicalEye/main.cpp Tools/AnatomicalEye/EyeModel.cpp)
target_link_libraries(EyeConverter PRIVATE E999Conversion)
target_sources(EyeConverter PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/Version.rc")
add_dependencies(Editor EyeConverter)
if(BUILD_TESTING)
 add_executable(EyeModelTests Tests/EyeModelTests.cpp Tools/AnatomicalEye/EyeModel.cpp)
 target_link_libraries(EyeModelTests PRIVATE E999Conversion)
 add_test(NAME EyeModelTests COMMAND EyeModelTests)
 add_executable(EyeGpuTests Tests/EyeGpuTests.cpp)
 target_link_libraries(EyeGpuTests PRIVATE EngineRuntime d3dcompiler)
 add_executable(NativeHairGpuTests Tests/NativeHairGpuTests.cpp)
 target_link_libraries(NativeHairGpuTests PRIVATE EngineRuntime d3dcompiler)
endif()

if(BUILD_TESTING AND E999_DXC)
 set(ctf_fixture "${CMAKE_CURRENT_BINARY_DIR}/TestShaders/CtfFixture.cso")
 add_custom_command(OUTPUT "${ctf_fixture}"
  COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/TestShaders"
  COMMAND "${E999_DXC}" -T cs_6_5 -E Main -HV 2021 -nologo "${CMAKE_CURRENT_SOURCE_DIR}/Tests/Shaders/CtfFixture.hlsl" -Fo "${ctf_fixture}"
  DEPENDS Tests/Shaders/CtfFixture.hlsl Shaders/RayTracing/RtCollaborativeFilter.hlsli VERBATIM)
 add_executable(CtfTests Tests/CtfTests.cpp "${ctf_fixture}")
 target_link_libraries(CtfTests PRIVATE EngineRuntime d3dcompiler)
 add_test(NAME CtfTests COMMAND CtfTests "${ctf_fixture}")
 set_tests_properties(CtfTests PROPERTIES TIMEOUT 120 LABELS gpu RUN_SERIAL TRUE)
 # Uses the already-built runtime shaders so this test can be rebuilt while a
 # separate GPU validation run retains its frozen pipeline files.
 add_executable(CtfMaterialTests Tests/RtMaterialTests.cpp)
 target_link_libraries(CtfMaterialTests PRIVATE EngineRuntime d3dcompiler)
 add_test(NAME CtfMaterialTests COMMAND CtfMaterialTests --ctf-only --quick)  # GBV RT PSO exceeded 16 GB after the RT cinema shader (2026-12-02); full GBV: run without --quick
 set_tests_properties(CtfMaterialTests PROPERTIES TIMEOUT 1800 LABELS gpu RUN_SERIAL TRUE SKIP_RETURN_CODE 77)
endif()

# Cluster hierarchy baking (RtClusterBaker) is defined before EngineRuntime, which uses it for RT cluster LOD.
if(BUILD_TESTING AND TARGET RtClusterBaker)
 add_executable(ClusterLodTests Tests/ClusterLodTests.cpp)
 target_link_libraries(ClusterLodTests PRIVATE RtClusterBaker)
 add_test(NAME ClusterLodTests COMMAND ClusterLodTests)
 set_tests_properties(ClusterLodTests PROPERTIES TIMEOUT 120)
 if(E999_DXC AND EXISTS "${E999_NVAPI_ROOT}/amd64/nvapi64.lib" AND TARGET EngineRuntime)
  set(cluster_ray_fixture "${CMAKE_CURRENT_BINARY_DIR}/TestShaders/ClusterLodRay.cso")
  add_custom_command(OUTPUT "${cluster_ray_fixture}"
   COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/TestShaders"
   COMMAND "${E999_DXC}" -T cs_6_5 -E Main -nologo "${CMAKE_CURRENT_SOURCE_DIR}/Tests/Shaders/ClusterLodRay.hlsl" -Fo "${cluster_ray_fixture}"
   DEPENDS Tests/Shaders/ClusterLodRay.hlsl VERBATIM)
  add_executable(ClusterLodGpuTests Tests/ClusterLodGpuTests.cpp "${cluster_ray_fixture}")
  target_link_libraries(ClusterLodGpuTests PRIVATE EngineRuntime RtClusterBaker d3dcompiler)
  add_test(NAME ClusterLodGpuTests COMMAND ClusterLodGpuTests "${cluster_ray_fixture}")
  set_tests_properties(ClusterLodGpuTests PROPERTIES TIMEOUT 300 LABELS gpu)
 endif()
endif()

# Portable neural BRDF loader validation; renderer integration is separate.
set(E999_RTXNS_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/out/deps/RTXNS-1.5.0/source/RTXNS-f309ae68677a67060cc6ded2d0af925a3931435f")
if(BUILD_TESTING AND EXISTS "${E999_RTXNS_ROOT}/assets/data/disney.ns.bin")
 add_executable(NeuralBrdfAssetTests Tests/NeuralBrdfAssetTests.cpp Engine/assets/NeuralBrdfAsset.cpp)
 target_compile_features(NeuralBrdfAssetTests PRIVATE cxx_std_17)
 target_include_directories(NeuralBrdfAssetTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
 if(MSVC)
  target_compile_options(NeuralBrdfAssetTests PRIVATE /utf-8 /W4 /permissive-)
 endif()
 add_test(NAME NeuralBrdfAssetTests COMMAND NeuralBrdfAssetTests "${E999_RTXNS_ROOT}/assets/data/disney.ns.bin")
 set_tests_properties(NeuralBrdfAssetTests PROPERTIES TIMEOUT 60)
endif()

# Metadata-only NTC asset validation. This does not expose a rendering toggle.
set(E999_NTC_HEADERS "${CMAKE_CURRENT_SOURCE_DIR}/out/deps/RTXNTC-0.10.0/source/RTXNTC-Library-35ec039503ef5e151c661beccc82390948dd5218/include")
set(E999_NTC_METADATA_DLL "${CMAKE_CURRENT_SOURCE_DIR}/out/deps/RTXNTC-0.10.0/sdk/bin/windows-x64/libntc.dll")
if(NOT EXISTS "${E999_NTC_HEADERS}/libntc/ntc.h" OR NOT EXISTS "${E999_NTC_METADATA_DLL}")
 message(FATAL_ERROR "Fetch pinned RTXNTC 0.10.0 with Tools/FetchNTC.ps1 first.")
endif()
foreach(ntc_target IN ITEMS EngineRuntime)
 if(TARGET ${ntc_target})
  target_sources(${ntc_target} PRIVATE Engine/assets/NtcAsset.cpp Engine/renderer/D3D12/D3D12NtcTexture.cpp)
  target_include_directories(${ntc_target} PRIVATE "${E999_NTC_HEADERS}")
 endif()
endforeach()
add_custom_command(TARGET DlssRuntime POST_BUILD
 COMMAND ${CMAKE_COMMAND} -E copy_if_different "${E999_NTC_METADATA_DLL}" "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/libntc.dll"
 COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/out/deps/RTXNTC-0.10.0/sdk/LICENSE.txt" "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/ntc.license.txt"
 COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/out/deps/RTXNTC-0.10.0/sdk/ThirdPartyLicenses.txt" "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/ntc.thirdparty.txt")
if(BUILD_TESTING AND EXISTS "${E999_NTC_HEADERS}/libntc/ntc.h" AND EXISTS "${E999_NTC_METADATA_DLL}")
 add_executable(NtcAssetTests Tests/NtcAssetTests.cpp Engine/assets/NtcAsset.cpp)
 target_compile_features(NtcAssetTests PRIVATE cxx_std_17)
 if(MSVC)
  target_compile_options(NtcAssetTests PRIVATE /utf-8 /W4 /permissive-)
 endif()
 target_include_directories(NtcAssetTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${E999_NTC_HEADERS}")
 add_test(NAME NtcAssetTests COMMAND NtcAssetTests "${CMAKE_CURRENT_SOURCE_DIR}/Tests/Assets/NtcGradient.ntc" "${E999_NTC_METADATA_DLL}")
 add_test(NAME NtcAlbedoAssetTests COMMAND NtcAssetTests "${CMAKE_CURRENT_SOURCE_DIR}/Tests/Assets/NtcAlbedo.ntc" "${E999_NTC_METADATA_DLL}")
 set_tests_properties(NtcAssetTests PROPERTIES TIMEOUT 60)
 if(E999_DXC)
  set(ntc_fixture "${CMAKE_CURRENT_BINARY_DIR}/TestShaders/NtcInferenceFixture.cso")
  file(GLOB_RECURSE ntc_inference_headers CONFIGURE_DEPENDS "${E999_NTC_HEADERS}/libntc/shaders/*")
  add_custom_command(OUTPUT "${ntc_fixture}"
   COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/TestShaders"
   COMMAND "${E999_DXC}" -I "${E999_NTC_HEADERS}" -T cs_6_5 -E Main -HV 2021 -nologo "${CMAKE_CURRENT_SOURCE_DIR}/Tests/Shaders/NtcInferenceFixture.hlsl" -Fo "${ntc_fixture}"
   DEPENDS Tests/Shaders/NtcInferenceFixture.hlsl ${ntc_inference_headers} VERBATIM)
  add_executable(NtcTextureGpuTests Tests/NtcTextureGpuTests.cpp Engine/assets/NtcAsset.cpp Engine/renderer/D3D12/D3D12NtcTexture.cpp "${ntc_fixture}")
  target_include_directories(NtcTextureGpuTests PRIVATE "${E999_NTC_HEADERS}")
  target_link_libraries(NtcTextureGpuTests PRIVATE EngineRuntime d3dcompiler)
  if(MSVC)
   target_compile_options(NtcTextureGpuTests PRIVATE /utf-8 /W4 /permissive-)
  endif()
  add_test(NAME NtcTextureGpuTests COMMAND NtcTextureGpuTests "${CMAKE_CURRENT_SOURCE_DIR}/Tests/Assets/NtcGradient.ntc" "${E999_NTC_METADATA_DLL}" "${ntc_fixture}")
  set_tests_properties(NtcTextureGpuTests PROPERTIES TIMEOUT 120 LABELS gpu RUN_SERIAL TRUE)
  set(ntc_bindless_fixture "${CMAKE_CURRENT_BINARY_DIR}/TestShaders/NtcBindlessFixture.cso")
  add_custom_command(OUTPUT "${ntc_bindless_fixture}"
   COMMAND "${E999_DXC}" -I "${E999_NTC_HEADERS}" -T cs_6_5 -E Main -HV 2021 -nologo "${CMAKE_CURRENT_SOURCE_DIR}/Tests/Shaders/NtcBindlessFixture.hlsl" -Fo "${ntc_bindless_fixture}"
   DEPENDS Tests/Shaders/NtcBindlessFixture.hlsl ${ntc_inference_headers} VERBATIM)
  target_sources(NtcTextureGpuTests PRIVATE "${ntc_bindless_fixture}")
  add_test(NAME NtcBindlessGpuTests COMMAND NtcTextureGpuTests "${CMAKE_CURRENT_SOURCE_DIR}/Tests/Assets/NtcGradient.ntc" "${E999_NTC_METADATA_DLL}" "${ntc_bindless_fixture}" --bindless)
  set_tests_properties(NtcBindlessGpuTests PROPERTIES TIMEOUT 300 LABELS gpu RUN_SERIAL TRUE)
 endif()
endif()
e999_dxr_shader(-nologo -T cs_6_5 -E Main "${CMAKE_CURRENT_SOURCE_DIR}/Shaders/RayTracing/RtHairResolve.hlsl" -Fo "$<TARGET_FILE_DIR:Engine>/Shaders/RtHairResolve.cso")
if(BUILD_TESTING)
 add_executable(NtcMaterialGpuTests Tests/NtcMaterialGpuTests.cpp)
 target_link_libraries(NtcMaterialGpuTests PRIVATE EngineRuntime d3dcompiler)
 add_test(NAME NtcMaterialGpuTests COMMAND NtcMaterialGpuTests "${CMAKE_CURRENT_SOURCE_DIR}/Tests/Assets/NtcAlbedo.png" "${CMAKE_CURRENT_SOURCE_DIR}/Tests/Assets/NtcAlbedo.ntc" "${CMAKE_CURRENT_SOURCE_DIR}/Tests/Assets/NtcGradient.ntc" --quick) # full GBV hung the GPU (TDR) in the NRC stage on 2026-10-16
 set_tests_properties(NtcMaterialGpuTests PROPERTIES TIMEOUT 5400 LABELS gpu RUN_SERIAL TRUE)
endif()
# Static-camera stability probe and long-history floor energy regression.
if(TARGET DxrShaders AND TARGET DlssRuntime)
 add_executable(DlssStabilityProbe Tests/DlssStabilityProbe.cpp)
 target_link_libraries(DlssStabilityProbe PRIVATE EngineRuntime wintrust)
 target_include_directories(DlssStabilityProbe PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${E999_STREAMLINE_ROOT}/include")
 target_compile_options(DlssStabilityProbe PRIVATE /utf-8)
 add_dependencies(DlssStabilityProbe DxrShaders DlssRuntime)
 if(BUILD_TESTING)
  add_test(NAME RtTemporalEnergyTests COMMAND DlssStabilityProbe "${CMAKE_CURRENT_BINARY_DIR}/tests/rt-temporal-energy" default-floor 4096 1.5)
  set_tests_properties(RtTemporalEnergyTests PROPERTIES TIMEOUT 240 SKIP_RETURN_CODE 77 RUN_SERIAL TRUE LABELS "GPU" ENVIRONMENT "E999_BACKGROUND=1;E999_PSO_WARMUP=0")
  add_test(NAME RtSrDenoiseStabilityTests COMMAND DlssStabilityProbe "${CMAKE_CURRENT_BINARY_DIR}/tests/rt-sr-denoise" default-floor-no-rr 1024 1.5)
  set_tests_properties(RtSrDenoiseStabilityTests PROPERTIES TIMEOUT 240 SKIP_RETURN_CODE 77 RUN_SERIAL TRUE LABELS "GPU" ENVIRONMENT "E999_BACKGROUND=1;E999_PSO_WARMUP=0")
 endif()
endif()
# Collect every e999_dxr_shader output; keep this after the last variant.
if(TARGET DxrShaders)
 get_property(dxr_outputs GLOBAL PROPERTY E999_DXR_OUTPUTS)
 add_custom_target(DxrShaderBinaries DEPENDS ${dxr_outputs})
 add_dependencies(DxrShaders DxrShaderBinaries)
 # Guard against silent shader growth (see Tools/RtShaderBudget.txt).
 add_custom_command(TARGET DxrShaderBinaries POST_BUILD
  COMMAND ${CMAKE_COMMAND} "-DSHADERS=${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/Shaders" "-DBUDGET=${CMAKE_CURRENT_SOURCE_DIR}/Tools/RtShaderBudget.txt"
   -P "${CMAKE_CURRENT_SOURCE_DIR}/Tools/CheckShaderBudget.cmake"
  VERBATIM)
endif()

if(BUILD_TESTING AND TARGET CinemaTools)
    add_executable(CinemaQueueSmoke Tests/CinemaQueueSmoke.cpp)
    target_compile_definitions(CinemaQueueSmoke PRIVATE NOMINMAX QT_NO_KEYWORDS)
    target_compile_options(CinemaQueueSmoke PRIVATE /utf-8)
    target_link_libraries(CinemaQueueSmoke PRIVATE CinemaTools E999Exr)
    add_dependencies(CinemaQueueSmoke Editor Engine E999Converter)
    add_test(NAME CinemaQueueSmoke COMMAND CinemaQueueSmoke)
    set_tests_properties(CinemaQueueSmoke PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}" TIMEOUT 1000 RUN_SERIAL TRUE LABELS "gpu")
endif()
