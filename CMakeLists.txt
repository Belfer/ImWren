cmake_minimum_required (VERSION 3.22)

project (ImWren VERSION 0.1.0 LANGUAGES C CXX)

set (IMWREN_TOP_LEVEL OFF)
if (CMAKE_CURRENT_SOURCE_DIR STREQUAL CMAKE_SOURCE_DIR)
    set (IMWREN_TOP_LEVEL ON)
endif ()

option (IMWREN_BUILD_UI "Build the ImGui editor and debug panel (ImWren::ImWren); OFF builds just the VM and the debugger" ON)
option (IMWREN_FETCH_DEPS "Download Dear ImGui and ImGuiColorTextEdit when their targets do not exist" ${IMWREN_TOP_LEVEL})
option (IMWREN_BUILD_EXAMPLE "Build the example (GLFW + OpenGL 3)" ${IMWREN_TOP_LEVEL})
set (IMWREN_IMGUI_TARGET "imgui" CACHE STRING "Your Dear ImGui target (1.92 or newer)")
set (IMWREN_TEXTEDITOR_TARGET "ImGuiColorTextEdit" CACHE STRING "Your ImGuiColorTextEdit target (goossens/ImGuiColorTextEdit)")

# ---- Wren, with the debugger hooks ------------------------------------------------------------
#
# The debugger needs hooks that upstream Wren does not have yet. Until they are merged into
# wren-lang/wren, ImWren builds Wren from a fork that carries them: branch dev of Belfer/wren,
# which is upstream main plus every feature of the fork (debugger hooks, GC fixes, WeakRef,
# signals). ImWren's stable branch pins the near-vanilla branch imwren instead.
# To build against a local Wren checkout instead, set FETCHCONTENT_SOURCE_DIR_WREN to its path.
# If your project already builds a Wren with the hooks, set IMWREN_WREN_TARGET to its target.

set (IMWREN_WREN_TARGET "" CACHE STRING "Your Wren target, with the debugger hooks and src/vm among its include directories; empty builds Wren from IMWREN_WREN_REPOSITORY")
set (IMWREN_WREN_REPOSITORY "https://github.com/Belfer/wren.git" CACHE STRING "Git repository of a Wren with the debugger hooks")
set (IMWREN_WREN_TAG "1c8bf8d1" CACHE STRING "Commit, tag or branch of IMWREN_WREN_REPOSITORY to build")

if (IMWREN_WREN_TARGET)
    if (NOT TARGET ${IMWREN_WREN_TARGET})
        message (FATAL_ERROR "ImWren: no target '${IMWREN_WREN_TARGET}' (IMWREN_WREN_TARGET). Add your Wren first, or leave IMWREN_WREN_TARGET empty to build Wren from ${IMWREN_WREN_REPOSITORY}.")
    endif ()

    # Check the headers it exposes where they can be found (plain paths, not generator expressions)
    get_target_property (_imwren_wren_includes ${IMWREN_WREN_TARGET} INTERFACE_INCLUDE_DIRECTORIES)
    set (_imwren_wren_h "")
    set (_imwren_wren_vm_h "")
    set (_imwren_wren_unknown OFF)
    foreach (_dir IN LISTS _imwren_wren_includes)
        if (_dir MATCHES "\\$<")
            set (_imwren_wren_unknown ON)
        elseif (EXISTS "${_dir}/wren.h" AND NOT _imwren_wren_h)
            set (_imwren_wren_h "${_dir}/wren.h")
        endif ()
        if (EXISTS "${_dir}/wren_vm.h")
            set (_imwren_wren_vm_h "${_dir}/wren_vm.h")
        endif ()
    endforeach ()
    if (_imwren_wren_h)
        file (STRINGS "${_imwren_wren_h}" _imwren_wren_hooks REGEX "debugLineFn")
        if (NOT _imwren_wren_hooks)
            message (FATAL_ERROR "ImWren: the Wren of target '${IMWREN_WREN_TARGET}' (${_imwren_wren_h}) has no debugger hooks. "
                "Build it from ${IMWREN_WREN_REPOSITORY} (branch dev), or leave IMWREN_WREN_TARGET empty.")
        endif ()
    endif ()
    if (NOT _imwren_wren_vm_h AND NOT _imwren_wren_unknown)
        message (FATAL_ERROR "ImWren: target '${IMWREN_WREN_TARGET}' does not expose Wren's src/vm headers. "
            "The debugger reads the VM's internals: add src/vm to its PUBLIC or INTERFACE include directories.")
    endif ()

    add_library (imwren_wren INTERFACE)
    target_link_libraries (imwren_wren INTERFACE ${IMWREN_WREN_TARGET})
else ()
    include (FetchContent)
    FetchContent_Declare (wren GIT_REPOSITORY ${IMWREN_WREN_REPOSITORY} GIT_TAG ${IMWREN_WREN_TAG})
    FetchContent_MakeAvailable (wren)

    if (NOT EXISTS "${wren_SOURCE_DIR}/src/vm/wren_vm.c")
        message (FATAL_ERROR "ImWren: '${wren_SOURCE_DIR}' is not a Wren source tree.")
    endif ()
    file (STRINGS "${wren_SOURCE_DIR}/src/include/wren.h" _imwren_wren_hooks REGEX "debugLineFn")
    if (NOT _imwren_wren_hooks)
        message (FATAL_ERROR "ImWren: the Wren in '${wren_SOURCE_DIR}' has no debugger hooks. "
            "Use ${IMWREN_WREN_REPOSITORY} at a commit that has them (IMWREN_WREN_TAG).")
    endif ()

    add_library (imwren_wren STATIC
        ${wren_SOURCE_DIR}/src/optional/wren_opt_meta.c
        ${wren_SOURCE_DIR}/src/optional/wren_opt_random.c
        ${wren_SOURCE_DIR}/src/vm/wren_compiler.c
        ${wren_SOURCE_DIR}/src/vm/wren_core.c
        ${wren_SOURCE_DIR}/src/vm/wren_debug.c
        ${wren_SOURCE_DIR}/src/vm/wren_primitive.c
        ${wren_SOURCE_DIR}/src/vm/wren_utils.c
        ${wren_SOURCE_DIR}/src/vm/wren_value.c
        ${wren_SOURCE_DIR}/src/vm/wren_vm.c
    )
    # vm/ is public too: the debugger (and hosts that need them) read the VM's internals
    target_include_directories (imwren_wren PUBLIC
        "${wren_SOURCE_DIR}/src/include"
        "${wren_SOURCE_DIR}/src/optional"
        "${wren_SOURCE_DIR}/src/vm"
    )
    if (MSVC)
        target_compile_definitions (imwren_wren PRIVATE _CRT_SECURE_NO_WARNINGS)
    endif ()
    if (UNIX)
        target_link_libraries (imwren_wren PUBLIC m)
    endif ()
endif ()
add_library (ImWren::Wren ALIAS imwren_wren)

# ---- The debugger (no ImGui) ------------------------------------------------------------------

add_library (imwren_debugger STATIC src/debugger.cpp include/imwren/debugger.h)
add_library (ImWren::Debugger ALIAS imwren_debugger)
target_include_directories (imwren_debugger PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries (imwren_debugger PUBLIC imwren_wren)
target_compile_features (imwren_debugger PUBLIC cxx_std_17)

# ---- The editor and debug panel ---------------------------------------------------------------

if (IMWREN_BUILD_UI)
    include (FetchContent)

    if (NOT TARGET ${IMWREN_IMGUI_TARGET})
        if (NOT IMWREN_FETCH_DEPS)
            message (FATAL_ERROR "ImWren: no target '${IMWREN_IMGUI_TARGET}'. Add Dear ImGui first and set IMWREN_IMGUI_TARGET, or turn on IMWREN_FETCH_DEPS.")
        endif ()
        FetchContent_Declare (imgui GIT_REPOSITORY https://github.com/ocornut/imgui.git GIT_TAG v1.93.1-docking GIT_SHALLOW ON)
        FetchContent_MakeAvailable (imgui)
        add_library (${IMWREN_IMGUI_TARGET} STATIC
            ${imgui_SOURCE_DIR}/imgui.cpp
            ${imgui_SOURCE_DIR}/imgui_demo.cpp
            ${imgui_SOURCE_DIR}/imgui_draw.cpp
            ${imgui_SOURCE_DIR}/imgui_tables.cpp
            ${imgui_SOURCE_DIR}/imgui_widgets.cpp
            ${imgui_SOURCE_DIR}/misc/cpp/imgui_stdlib.cpp
        )
        target_include_directories (${IMWREN_IMGUI_TARGET} PUBLIC ${imgui_SOURCE_DIR})
        set (IMWREN_IMGUI_DIR ${imgui_SOURCE_DIR})
    endif ()

    if (NOT TARGET ${IMWREN_TEXTEDITOR_TARGET})
        if (NOT IMWREN_FETCH_DEPS)
            message (FATAL_ERROR "ImWren: no target '${IMWREN_TEXTEDITOR_TARGET}'. Add ImGuiColorTextEdit first and set IMWREN_TEXTEDITOR_TARGET, or turn on IMWREN_FETCH_DEPS.")
        endif ()
        FetchContent_Declare (ImGuiColorTextEdit GIT_REPOSITORY https://github.com/goossens/ImGuiColorTextEdit.git
            GIT_TAG 17981ba721317e27b84f5c0e1db7b9c53a1cdb55)
        FetchContent_MakeAvailable (ImGuiColorTextEdit)
        add_library (${IMWREN_TEXTEDITOR_TARGET} STATIC ${imguicolortextedit_SOURCE_DIR}/TextEditor.cpp)
        target_include_directories (${IMWREN_TEXTEDITOR_TARGET} PUBLIC ${imguicolortextedit_SOURCE_DIR})
        target_link_libraries (${IMWREN_TEXTEDITOR_TARGET} PUBLIC ${IMWREN_IMGUI_TARGET})
        target_compile_features (${IMWREN_TEXTEDITOR_TARGET} PUBLIC cxx_std_17)
        if (MSVC)
            target_compile_options (${IMWREN_TEXTEDITOR_TARGET} PRIVATE /utf-8)
        endif ()
    endif ()

    add_library (imwren STATIC
        src/language.cpp
        src/editor.cpp
        src/debug_panel.cpp
        include/imwren/imwren.h
        include/imwren/language.h
        include/imwren/editor.h
    )
    add_library (ImWren::ImWren ALIAS imwren)
    target_link_libraries (imwren PUBLIC imwren_debugger ${IMWREN_IMGUI_TARGET} ${IMWREN_TEXTEDITOR_TARGET})
    if (MSVC)
        target_compile_options (imwren PRIVATE /utf-8)
    endif ()
endif ()

# ---- Tests and example ------------------------------------------------------------------------

option (IMWREN_BUILD_TESTS "Build the debugger tests" ${IMWREN_TOP_LEVEL})
if (IMWREN_BUILD_TESTS)
    enable_testing ()
    add_executable (imwren_debugger_test tests/debugger_test.cpp)
    target_link_libraries (imwren_debugger_test PRIVATE imwren_debugger)
    add_test (NAME debugger COMMAND imwren_debugger_test)
    if (IMWREN_BUILD_UI)
        add_executable (imwren_editor_test tests/editor_test.cpp)
        target_link_libraries (imwren_editor_test PRIVATE imwren)
        add_test (NAME editor COMMAND imwren_editor_test)
    endif ()
endif ()

if (IMWREN_BUILD_EXAMPLE AND IMWREN_BUILD_UI)
    add_subdirectory (example)
endif ()
