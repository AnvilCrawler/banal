# banal/rpc — agent-control layer (spec 09 / M9).
# A token-authenticated JSON-RPC 2.0 server over localhost, with the same
# command registry backing the CLI (banalctl), the MCP stdio server (banalctl
# mcp) and batch front-ends. Depends only on banalcore + banalecs: it drives the
# ECS through Scene/Entity wrappers and the type-erased ComponentRegistry, so it
# builds and runs headless with no renderer or Vulkan.
add_library(banalrpc STATIC
    src/Base.cpp
    src/JsonRpc.cpp
    src/Command.cpp
    src/BanalContext.cpp
    src/HttpServer.cpp
    src/Client.cpp
    src/McpServer.cpp
    src/SceneStore.cpp
    src/RpcServer.cpp
    src/AllCommands.cpp
    src/commands/SystemCommands.cpp
    src/commands/SceneCommands.cpp
    src/commands/EntityCommands.cpp
    src/commands/ComponentCommands.cpp
    src/commands/PlayCommands.cpp
    src/commands/LogCommands.cpp
    src/commands/TestCommands.cpp
    src/commands/ProjectCommands.cpp
    src/commands/AssetCommands.cpp
    src/commands/PrefabCommands.cpp
    src/commands/ScriptCommands.cpp
    src/commands/PhysicsCommands.cpp
    src/commands/AudioCommands.cpp
    src/commands/InputCommands.cpp
    src/commands/ScreenshotCommands.cpp
    src/commands/ExportCommands.cpp
)

target_include_directories(banalrpc PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
)
# Physics headers live at src/banal/physics/*.hpp and include ECS headers as
# <banal/ecs/include/...>, so the src root must be on the include path.
# PUBLIC: the test suite includes <banal/rpc/src/SocketCompat.hpp> from here.
target_include_directories(banalrpc PUBLIC "${CMAKE_SOURCE_DIR}/src")

target_compile_features(banalrpc PUBLIC cxx_std_20)
set_target_properties(banalrpc PROPERTIES CXX_EXTENSIONS OFF)

# POSIX sockets for the HTTP server; core + ecs for the types it drives; the
# subsystem libraries (asset, physics, audio, scripting, export) back the
# command families. Still no renderer dependency: everything is headless.
target_link_libraries(banalrpc PUBLIC
    banalcore banalecs banalasset banaudio banalphysics banascript banal_export
    Threads::Threads)

if(WIN32)
    target_link_libraries(banalrpc PUBLIC ws2_32)
endif()

if(CMAKE_BUILD_TYPE STREQUAL "Dist")
  target_compile_definitions(banalrpc PUBLIC BS_DIST=1)
endif()

# Front-ends. banalctl is the CLI; banalctl-mcp is the stdio MCP server. Both
# link the rpc library (which pulls in the command registry + context).
add_executable(banalctl cli/main.cpp)
target_link_libraries(banalctl PRIVATE banalrpc)

add_executable(banalctl-mcp src/mcp/main.cpp)
target_link_libraries(banalctl-mcp PRIVATE banalrpc)
