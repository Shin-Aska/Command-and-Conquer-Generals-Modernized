# The preview uses the device-independent hazard material and its approved
# palette. No game client, legacy device, game logic or map assets are linked.
set(cloud_sources "${CMAKE_CURRENT_SOURCE_DIR}/../../GameEngineDevice/Source/W3DDevice/GameClient")
add_executable(vegetation_preview_gpu Preview.cpp Scene.cpp Grass.cpp Renderer.cpp
    Interactions.cpp InteractionChecks.cpp Artwork.cpp Effects.cpp FalloutHaze.cpp
    ${cloud_sources}/HazardCloud.cpp ${cloud_sources}/HazardCloudCore.cpp
    ${cloud_sources}/HazardCloudFlow.cpp ${cloud_sources}/HazardCloudShader.cpp)
target_link_libraries(vegetation_preview_gpu PRIVATE ZH::SdlGpu)
set_target_properties(vegetation_preview_gpu PROPERTIES
    CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
