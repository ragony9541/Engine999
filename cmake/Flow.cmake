# NVIDIA Flow 2.x (BSD-3-Clause, shipped inside the pinned PhysX archive) with the Engine999
# D3D12 backend (Engine/fluid/flow). Upstream Flow only has Vulkan and CPU device backends and
# compiles shaders with Slang; here Tools/FlowShaderGen compiles them to DXIL with the Windows
# SDK DXC and the Vulkan backend is left out.
get_filename_component(E999_FLOW_ROOT "${E999_PHYSX_ROOT}/../flow" ABSOLUTE)
if(NOT EXISTS "${E999_FLOW_ROOT}/include/nvflow/NvFlow.h" OR NOT E999_DXC)
    message(FATAL_ERROR "NVIDIA Flow (flow/ in the PhysX archive, Tools/InstallPhysX.ps1) and the Windows SDK DXC are required for fluids")
endif()
get_filename_component(e999_dxc_dir "${E999_DXC}" DIRECTORY)
set(E999_DXCOMPILER "${e999_dxc_dir}/dxcompiler.dll")

add_executable(FlowShaderGen Tools/FlowShaderGen.cpp)
target_compile_features(FlowShaderGen PRIVATE cxx_std_17)

set(E999_FLOW_GENERATED "${CMAKE_BINARY_DIR}/flowgen")
file(GLOB_RECURSE e999_flow_shader_inputs CONFIGURE_DEPENDS
    "${E999_FLOW_ROOT}/source/nvflow/shaders/*" "${E999_FLOW_ROOT}/source/nvflowext/shaders/*"
    "${E999_FLOW_ROOT}/include/nvflow/shaders/*" "${E999_FLOW_ROOT}/include/nvflowext/shaders/*"
    "${E999_FLOW_ROOT}/include/nvflow/nanovdb/*")
set(e999_flow_stamps)
foreach(e999_flow_project nvflow/NvFlow nvflowext/NvFlowExt)
    get_filename_component(e999_flow_lib "${e999_flow_project}" DIRECTORY)
    set(e999_stamp "${E999_FLOW_GENERATED}/${e999_flow_lib}.stamp")
    add_custom_command(OUTPUT "${e999_stamp}"
        COMMAND FlowShaderGen "${E999_DXCOMPILER}" "${E999_FLOW_ROOT}" "${E999_FLOW_ROOT}/source/${e999_flow_project}.nfproj" "${E999_FLOW_GENERATED}/${e999_flow_lib}"
        COMMAND ${CMAKE_COMMAND} -E touch "${e999_stamp}"
        DEPENDS FlowShaderGen "${E999_FLOW_ROOT}/source/${e999_flow_project}.nfproj" ${e999_flow_shader_inputs}
        COMMENT "FlowShaderGen ${e999_flow_lib}"
        VERBATIM)
    list(APPEND e999_flow_stamps "${e999_stamp}")
endforeach()
# Engine999's own Flow passes (RT fluid volume), compiled the same way.
file(GLOB e999_fluid_shader_inputs CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/Engine/fluid/shaders/*")
add_custom_command(OUTPUT "${E999_FLOW_GENERATED}/e999fluid.stamp"
    COMMAND FlowShaderGen "${E999_DXCOMPILER}" "${E999_FLOW_ROOT}" "${CMAKE_CURRENT_SOURCE_DIR}/Engine/fluid/E999Fluid.nfproj" "${E999_FLOW_GENERATED}/e999fluid"
    COMMAND ${CMAKE_COMMAND} -E touch "${E999_FLOW_GENERATED}/e999fluid.stamp"
    DEPENDS FlowShaderGen "${CMAKE_CURRENT_SOURCE_DIR}/Engine/fluid/E999Fluid.nfproj" ${e999_fluid_shader_inputs} ${e999_flow_shader_inputs}
    COMMENT "FlowShaderGen e999fluid"
    VERBATIM)
list(APPEND e999_flow_stamps "${E999_FLOW_GENERATED}/e999fluid.stamp")
add_custom_target(FlowShaders DEPENDS ${e999_flow_stamps})

# nvflow.dll (simulation core) and nvflowext.dll (emitters, rendering ops, device backend), as
# upstream builds them; NvFlowLoader.h loads both by name. Each links its own copy of shared/.
file(GLOB e999_flow_shared "${E999_FLOW_ROOT}/shared/*.cpp")
file(GLOB e999_flow_core "${E999_FLOW_ROOT}/source/nvflow/*.cpp")
add_library(nvflow SHARED ${e999_flow_shared} ${e999_flow_core})
target_include_directories(nvflow PRIVATE "${E999_FLOW_ROOT}/shared" "${E999_FLOW_ROOT}/include/nvflow"
    "${E999_FLOW_ROOT}/include/nvflow/shaders" "${E999_FLOW_GENERATED}/nvflow")
add_dependencies(nvflow FlowShaders)

file(GLOB e999_flow_ext "${E999_FLOW_ROOT}/source/nvflowext/*.cpp" "${E999_FLOW_ROOT}/source/nvflowext/opt/*.cpp")
list(REMOVE_ITEM e999_flow_ext "${E999_FLOW_ROOT}/source/nvflowext/NvFlowExt.cpp")
file(GLOB e999_flow_d3d12 CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/Engine/fluid/flow/*.cpp" "${CMAKE_CURRENT_SOURCE_DIR}/Engine/fluid/flow/*.h")
add_library(nvflowext SHARED ${e999_flow_shared} ${e999_flow_ext} ${e999_flow_d3d12})
target_include_directories(nvflowext PRIVATE "${E999_FLOW_ROOT}/shared" "${E999_FLOW_ROOT}/include/nvflow"
    "${E999_FLOW_ROOT}/include/nvflow/shaders" "${E999_FLOW_ROOT}/include/nvflowext" "${E999_FLOW_ROOT}/include/nvflowext/shaders"
    "${E999_FLOW_GENERATED}/nvflowext" "${CMAKE_CURRENT_SOURCE_DIR}/Engine/fluid/flow")
target_compile_features(nvflowext PRIVATE cxx_std_17)
target_link_libraries(nvflowext PRIVATE d3d12 dxgi)
add_dependencies(nvflowext FlowShaders)
foreach(e999_flow_target nvflow nvflowext)
    target_compile_definitions(${e999_flow_target} PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
    if(MSVC)
        # Upstream builds with /fp:fast; keep its warnings out of our build log.
        target_compile_options(${e999_flow_target} PRIVATE /fp:fast /W1 /wd4550)
    endif()
endforeach()
# Engine999's own backend sources compile at the normal warning level.
set_source_files_properties(${e999_flow_d3d12} PROPERTIES COMPILE_OPTIONS "/W3")
# Engine side: FluidSimulation loads the DLLs at run time (NvFlowLoader), so EngineRuntime only
# needs the headers; the DLLs are built before anything that links EngineRuntime.
target_sources(EngineRuntime PRIVATE Engine/fluid/FluidSimulation.h Engine/fluid/FluidSimulation.cpp)
target_include_directories(EngineRuntime SYSTEM PRIVATE "${E999_FLOW_ROOT}/include/nvflow" "${E999_FLOW_ROOT}/include/nvflowext"
    "${E999_FLOW_ROOT}/include/nvflow/shaders" "${E999_FLOW_ROOT}/shared" "${E999_FLOW_GENERATED}/e999fluid" "${CMAKE_CURRENT_SOURCE_DIR}/Engine/fluid")
add_dependencies(EngineRuntime FlowShaders)
add_dependencies(EngineRuntime nvflow nvflowext)
set(E999_FLOW_INCLUDE_DIRS "${E999_FLOW_ROOT}/include/nvflow" "${E999_FLOW_ROOT}/include/nvflowext" "${E999_FLOW_ROOT}/shared" "${CMAKE_CURRENT_SOURCE_DIR}/Engine/fluid/flow")

if(BUILD_TESTING)
    add_executable(FlowD3D12Tests Tests/FlowD3D12Tests.cpp "${E999_FLOW_ROOT}/source/nvfloweditor/Camera.cpp")
    target_include_directories(FlowD3D12Tests PRIVATE ${E999_FLOW_INCLUDE_DIRS} "${E999_FLOW_ROOT}/include/nvflow/nanovdb" "${E999_FLOW_ROOT}/source/nvfloweditor")
    target_compile_features(FlowD3D12Tests PRIVATE cxx_std_17)
    target_link_libraries(FlowD3D12Tests PRIVATE d3d12 dxgi)
    add_dependencies(FlowD3D12Tests nvflow nvflowext)
    add_test(NAME FlowD3D12Tests COMMAND FlowD3D12Tests)
    set_tests_properties(FlowD3D12Tests PROPERTIES TIMEOUT 600 LABELS gpu RUN_SERIAL TRUE)
    # Engine path: FluidSimulation through the Raster and RT FluidPass hooks.
    add_executable(FluidSceneTests Tests/FluidSceneTests.cpp)
    target_link_libraries(FluidSceneTests PRIVATE EngineRuntime d3dcompiler)
    add_dependencies(FluidSceneTests DxrShaders CubeShader nvflow nvflowext)
    add_test(NAME FluidSceneTests COMMAND FluidSceneTests)
    set_tests_properties(FluidSceneTests PROPERTIES TIMEOUT 900 LABELS gpu RUN_SERIAL TRUE)
    # Real Run path: Ruby fluid.emitter -> Application -> FluidSimulation in Raster and RT.
    add_executable(FluidRuntimeTests Tests/FluidRuntimeTests.cpp)
    target_link_libraries(FluidRuntimeTests PRIVATE EngineRuntime)
    add_dependencies(FluidRuntimeTests DxrShaders CubeShader nvflow nvflowext)
    add_test(NAME FluidRuntimeTests COMMAND FluidRuntimeTests)
    set_tests_properties(FluidRuntimeTests PROPERTIES TIMEOUT 900 LABELS gpu RUN_SERIAL TRUE)
endif()

# Licence notice next to the programs for PhysX (PhysXGpu.dll, static PhysX) and NVIDIA Flow
# (nvflow.dll / nvflowext.dll): both are in the PhysX repository under its BSD-3-Clause LICENSE.md.
file(READ "${E999_PHYSX_ROOT}/../LICENSE.md" e999_physx_license)
file(WRITE "${CMAKE_BINARY_DIR}/physx-flow.license.txt" "NVIDIA PhysX SDK 5.9.0 and NVIDIA Flow 2 (github.com/NVIDIA-Omniverse/PhysX, tag 110.1-omni-and-physx-5.9.0)\n\nnvflow.dll and nvflowext.dll are built from the Flow sources of that release with modifications by\nEngine999: a D3D12 device backend (Engine/fluid/flow), shaders compiled with DXC (Tools/FlowShaderGen)\nand NvFlowExt.cpp changed to register the D3D12 backend instead of Vulkan/CPU.\n\n${e999_physx_license}")
add_custom_target(FlowLicense ALL
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_BINARY_DIR}/physx-flow.license.txt" "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/physx-flow.license.txt"
    VERBATIM)
add_dependencies(nvflowext FlowLicense)
