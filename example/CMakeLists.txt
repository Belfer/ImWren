# The example: a Wren script you can edit, run and debug, in a GLFW + OpenGL 3 window

if (NOT IMWREN_IMGUI_DIR)
    message (WARNING "ImWren: the example needs the ImGui sources it fetches itself (IMWREN_FETCH_DEPS); skipping it.")
    return ()
endif ()

include (FetchContent)
set (GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set (GLFW_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set (GLFW_BUILD_DOCS OFF CACHE BOOL "" FORCE)
set (GLFW_INSTALL OFF CACHE BOOL "" FORCE)
FetchContent_Declare (glfw GIT_REPOSITORY https://github.com/glfw/glfw.git GIT_TAG 3.4 GIT_SHALLOW ON)
FetchContent_MakeAvailable (glfw)
find_package (OpenGL REQUIRED)

add_executable (imwren_example
    main.cpp
    ${IMWREN_IMGUI_DIR}/backends/imgui_impl_glfw.cpp
    ${IMWREN_IMGUI_DIR}/backends/imgui_impl_opengl3.cpp
)
target_include_directories (imwren_example PRIVATE ${IMWREN_IMGUI_DIR}/backends)
target_link_libraries (imwren_example PRIVATE ImWren::ImWren glfw OpenGL::GL)
target_compile_definitions (imwren_example PRIVATE IMWREN_EXAMPLE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/")
if (MSVC)
    target_compile_options (imwren_example PRIVATE /utf-8)
    target_compile_definitions (imwren_example PRIVATE _CRT_SECURE_NO_WARNINGS)
endif ()
set_property (DIRECTORY ${CMAKE_SOURCE_DIR} PROPERTY VS_STARTUP_PROJECT imwren_example)
