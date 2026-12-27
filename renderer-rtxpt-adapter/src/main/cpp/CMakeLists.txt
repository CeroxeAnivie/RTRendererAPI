# External adapter plus independently audited upstream integration variants.
include("${CMAKE_CURRENT_LIST_DIR}/../../../../tools/RtxptProgressPatch.cmake")
rtr_apply_authorized_progress_patch()
include("${CMAKE_CURRENT_LIST_DIR}/../../../../tools/RtxptPackagedShaders.cmake")
rtr_apply_packaged_shader_variants()
include("${CMAKE_CURRENT_LIST_DIR}/../../../../tools/RtxptOfflinePatch.cmake")
rtr_apply_authorized_offline_preferences_patch()
include("${CMAKE_CURRENT_LIST_DIR}/../../../../tools/RtxptPipelineCachePatch.cmake")
rtr_apply_authorized_pipeline_cache_patch("${CMAKE_CURRENT_LIST_DIR}")
find_package(JNI REQUIRED COMPONENTS JVM)
add_library(rtrenderer_rtxpt SHARED "${CMAKE_CURRENT_LIST_DIR}/rtxpt_upstream_jni.cpp" "${CMAKE_CURRENT_LIST_DIR}/rtxpt_dense_graph_refresh.cpp")
target_link_libraries(rtrenderer_rtxpt PRIVATE RtxptCore d3d12 dxgi lz4_static)
target_include_directories(rtrenderer_rtxpt PRIVATE "${CMAKE_SOURCE_DIR}/External/Omm/external/lz4/lib")
if(MSVC)
    target_compile_options(rtrenderer_rtxpt PRIVATE /bigobj /utf-8)
    # Donut explicitly loads the signed SL DLL only when its session needs it.
    # Standard delay imports keep unused independent-lighting sessions offline.
    target_link_options(rtrenderer_rtxpt PRIVATE "/DELAYLOAD:sl.interposer.dll" "/PDBALTPATH:rtrenderer_rtxpt.pdb")
    target_link_libraries(rtrenderer_rtxpt PRIVATE delayimp)
endif()
target_include_directories(rtrenderer_rtxpt PRIVATE ${JNI_INCLUDE_DIRS})
target_compile_definitions(rtrenderer_rtxpt PRIVATE
    RTR_RTXPT_ADVANCED_SOURCE="${CMAKE_SOURCE_DIR}/Rtxpt/AdvancedSample.cpp")
add_executable(rtrenderer_jvm_host
    "${CMAKE_CURRENT_LIST_DIR}/rtxpt_jvm_host.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/rtxpt_jvm_host.manifest")
target_include_directories(rtrenderer_jvm_host PRIVATE ${JNI_INCLUDE_DIRS})
target_compile_features(rtrenderer_jvm_host PRIVATE cxx_std_20)
if(MSVC)
    target_link_options(rtrenderer_jvm_host PRIVATE "/PDBALTPATH:rtrenderer_jvm_host.pdb")
endif()
add_executable(rtr_resource_protocol_selftest EXCLUDE_FROM_ALL
    "${CMAKE_CURRENT_LIST_DIR}/rtxpt_resource_protocol_selftest.cpp")
target_compile_features(rtr_resource_protocol_selftest PRIVATE cxx_std_20)
target_link_libraries(rtr_resource_protocol_selftest PRIVATE d3d12 dxgi)
add_executable(rtr_frame_batch_selftest EXCLUDE_FROM_ALL
    "${CMAKE_CURRENT_LIST_DIR}/rtxpt_frame_batch_selftest.cpp")
target_compile_features(rtr_frame_batch_selftest PRIVATE cxx_std_20)
target_link_libraries(rtr_frame_batch_selftest PRIVATE RtxptCore)
set_target_properties(rtr_frame_batch_selftest PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/adapter-tests"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}/adapter-tests")
set_target_properties(rtr_resource_protocol_selftest PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/adapter-tests"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}/adapter-tests")

set(rtr_cpu_test_dir "${CMAKE_CURRENT_LIST_DIR}/../../test/cpp")
add_executable(RtrDirectVisibilitySelfTest EXCLUDE_FROM_ALL "${rtr_cpu_test_dir}/RtrDirectVisibilitySelfTest.cpp")
target_compile_features(RtrDirectVisibilitySelfTest PRIVATE cxx_std_20)
target_link_libraries(RtrDirectVisibilitySelfTest PRIVATE donut_core nvrhi)
set_target_properties(RtrDirectVisibilitySelfTest PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/adapter-tests"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}/adapter-tests")
add_custom_target(RtrDirectVisibilitySelfTest_check COMMAND "$<TARGET_FILE:RtrDirectVisibilitySelfTest>" DEPENDS RtrDirectVisibilitySelfTest VERBATIM)
add_executable(RtrLightingBudgetSelfTest EXCLUDE_FROM_ALL "${rtr_cpu_test_dir}/RtrLightingBudgetSelfTest.cpp")
target_compile_features(RtrLightingBudgetSelfTest PRIVATE cxx_std_20)
set_target_properties(RtrLightingBudgetSelfTest PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/adapter-tests"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}/adapter-tests")
add_custom_target(RtrLightingBudgetSelfTest_check COMMAND "$<TARGET_FILE:RtrLightingBudgetSelfTest>" DEPENDS RtrLightingBudgetSelfTest VERBATIM)
add_executable(RtrAuthoredNodeGroupsSelfTest EXCLUDE_FROM_ALL
    "${CMAKE_CURRENT_LIST_DIR}/rtxpt_dense_graph_refresh.cpp"
    "${rtr_cpu_test_dir}/RtrAuthoredNodeGroupsSelfTest.cpp")
target_compile_features(RtrAuthoredNodeGroupsSelfTest PRIVATE cxx_std_20)
target_link_libraries(RtrAuthoredNodeGroupsSelfTest PRIVATE donut_engine)
if(MSVC)
    # Donut includes UTF-8 headers without a BOM.
    target_compile_options(RtrAuthoredNodeGroupsSelfTest PRIVATE /utf-8)
endif()
set_target_properties(RtrAuthoredNodeGroupsSelfTest PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/adapter-tests"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}/adapter-tests")
add_custom_target(rtr_optical_cpu_check)
foreach(test IN ITEMS RtrDielectricProbeProjectionSelfTest RtrDirectionalFluxGridSelfTest RtrFiniteOpticalEmissionSelfTest RtrPointProjectionSelfTest RtrSunSegmentSelfTest)
    add_executable(${test} EXCLUDE_FROM_ALL "${rtr_cpu_test_dir}/${test}.cpp")
    target_compile_features(${test} PRIVATE cxx_std_20)
    target_compile_definitions(${test} PRIVATE NOMINMAX)
    set_target_properties(${test} PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/adapter-tests"
        RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}/adapter-tests")
    add_custom_target(${test}_check COMMAND "$<TARGET_FILE:${test}>" DEPENDS ${test} VERBATIM)
    add_dependencies(rtr_optical_cpu_check ${test}_check)
endforeach()

if(RTXPT_D3D_AGILITY_SDK_VERSION)
    target_compile_definitions(rtrenderer_jvm_host PRIVATE
        RTXPT_D3D_AGILITY_SDK_VERSION=${RTXPT_D3D_AGILITY_SDK_VERSION})
endif()
if(RTR_RUNTIME_DIRECTORY)
    foreach(target rtrenderer_rtxpt rtrenderer_jvm_host)
        set_target_properties(${target} PROPERTIES
            RUNTIME_OUTPUT_DIRECTORY "${RTR_RUNTIME_DIRECTORY}"
            RUNTIME_OUTPUT_DIRECTORY_RELEASE "${RTR_RUNTIME_DIRECTORY}")
    endforeach()
endif()

add_executable(rtr_receiver_arena_selftest EXCLUDE_FROM_ALL
    "${CMAKE_CURRENT_LIST_DIR}/rtxpt_receiver_arena_selftest.cpp")
target_compile_features(rtr_receiver_arena_selftest PRIVATE cxx_std_20)
target_link_libraries(rtr_receiver_arena_selftest PRIVATE nvrhi nvrhi_d3d12 DirectX-Headers d3d12 dxgi psapi)
if(RTR_RUNTIME_DIRECTORY)
    set_target_properties(rtr_receiver_arena_selftest PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${RTR_RUNTIME_DIRECTORY}"
        RUNTIME_OUTPUT_DIRECTORY_RELEASE "${RTR_RUNTIME_DIRECTORY}")
endif()
