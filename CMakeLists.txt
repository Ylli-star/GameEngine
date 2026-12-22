cmake_minimum_required(VERSION 3.24)
project(GameEngine VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(GAMEENGINE_BUILD_EDITOR "Build the GLFW/OpenGL/ImGui editor" ON)
option(GAMEENGINE_BUILD_TESTS "Build pure C++ command parser tests" ON)

add_library(GameEngineCore STATIC
    src/Scene.cpp
    src/CommandSystem.cpp
    src/UndoHistory.cpp
    src/SceneSerializer.cpp
    src/RuntimeSession.cpp
    src/SafeFileIO.cpp
    src/ContentHash.cpp
    src/SceneWriteLock.cpp
    src/ProjectPaths.cpp
    src/VersionControl.cpp
    src/PrimitiveMesh.cpp
)
target_include_directories(GameEngineCore PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_compile_features(GameEngineCore PUBLIC cxx_std_17)
find_package(Threads REQUIRED)
target_link_libraries(GameEngineCore PUBLIC Threads::Threads)

if(GAMEENGINE_BUILD_EDITOR)
    include(FetchContent)

    # Dependencies are downloaded during CMake configure (requires Git + internet).
    # Pinned versions make our first milestone reproducible.
    set(GLFW_BUILD_DOCS OFF CACHE BOOL "" FORCE)
    set(GLFW_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(GLM_BUILD_TESTS OFF CACHE BOOL "" FORCE)

    FetchContent_Declare(glfw
        GIT_REPOSITORY https://github.com/glfw/glfw.git
        GIT_TAG 3.5.1
        GIT_SHALLOW TRUE
    )
    FetchContent_Declare(glm
        GIT_REPOSITORY https://github.com/g-truc/glm.git
        GIT_TAG 1.0.2
        GIT_SHALLOW TRUE
    )
    FetchContent_Declare(imgui
        GIT_REPOSITORY https://github.com/ocornut/imgui.git
        GIT_TAG v1.91.9b-docking
        GIT_SHALLOW TRUE
    )
    FetchContent_Declare(glad
        GIT_REPOSITORY https://github.com/Dav1dde/glad.git
        GIT_TAG v2.0.8
        GIT_SHALLOW TRUE
    )

    FetchContent_MakeAvailable(glfw glm imgui glad)

    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    execute_process(
        COMMAND "${Python3_EXECUTABLE}" -c "import jinja2"
        RESULT_VARIABLE JINJA2_AVAILABLE
        OUTPUT_QUIET ERROR_QUIET
    )
    if(NOT JINJA2_AVAILABLE EQUAL 0)
        message(FATAL_ERROR "GLAD needs Python Jinja2. Install with: python -m pip install jinja2")
    endif()
    # GLAD 2 has its CMake generator in a subdirectory.
    add_subdirectory("${glad_SOURCE_DIR}/cmake" "${glad_BINARY_DIR}/cmake")
    glad_add_library(glad_gl_core_33 STATIC REPRODUCIBLE API gl:core=3.3 EXTENSIONS NONE)

    add_library(imgui STATIC
        "${imgui_SOURCE_DIR}/imgui.cpp"
        "${imgui_SOURCE_DIR}/imgui_draw.cpp"
        "${imgui_SOURCE_DIR}/imgui_tables.cpp"
        "${imgui_SOURCE_DIR}/imgui_widgets.cpp"
        "${imgui_SOURCE_DIR}/backends/imgui_impl_glfw.cpp"
        "${imgui_SOURCE_DIR}/backends/imgui_impl_opengl3.cpp"
    )
    target_include_directories(imgui PUBLIC
        "${imgui_SOURCE_DIR}"
        "${imgui_SOURCE_DIR}/backends"
    )
    target_link_libraries(imgui PUBLIC glfw)
    target_compile_definitions(imgui PUBLIC GLFW_INCLUDE_NONE)

    add_executable(GameEngine
        src/main.cpp
        src/Renderer.cpp
        src/EditorApp.cpp
    )
    target_include_directories(GameEngine PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_link_libraries(GameEngine PRIVATE GameEngineCore glfw glm::glm glad_gl_core_33 imgui)
    target_compile_definitions(GameEngine PRIVATE GLFW_INCLUDE_NONE)
    set_target_properties(GameEngine PROPERTIES VS_DEBUGGER_WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
endif()

if(GAMEENGINE_BUILD_TESTS)
    enable_testing()
    add_executable(CommandTests tests/CommandTests.cpp)
    target_link_libraries(CommandTests PRIVATE GameEngineCore)
    add_test(NAME CommandTests COMMAND CommandTests "${CMAKE_CURRENT_SOURCE_DIR}/commands")
    add_executable(SelectionTests tests/SelectionTests.cpp)
    target_link_libraries(SelectionTests PRIVATE GameEngineCore)
    add_test(NAME SelectionTests COMMAND SelectionTests "${CMAKE_CURRENT_SOURCE_DIR}/commands")
    add_executable(RuntimeTests tests/RuntimeTests.cpp)
    target_link_libraries(RuntimeTests PRIVATE GameEngineCore)
    add_test(NAME RuntimeTests COMMAND RuntimeTests "${CMAKE_CURRENT_SOURCE_DIR}/commands")
    add_executable(RegressionTests tests/RegressionTests.cpp)
    target_link_libraries(RegressionTests PRIVATE GameEngineCore)
    add_test(NAME RegressionTests COMMAND RegressionTests "${CMAKE_CURRENT_SOURCE_DIR}/commands")
endif()

if(GAMEENGINE_BUILD_TESTS)
    add_executable(LightingGitTests tests/LightingGitTests.cpp)
    target_link_libraries(LightingGitTests PRIVATE GameEngineCore)
    add_test(NAME LightingGitTests COMMAND LightingGitTests "${CMAKE_CURRENT_SOURCE_DIR}/commands")
endif()

if(GAMEENGINE_BUILD_TESTS)
    add_executable(PrimitiveCommandTests tests/PrimitiveCommandTests.cpp)
    target_link_libraries(PrimitiveCommandTests PRIVATE GameEngineCore)
    add_test(NAME PrimitiveCommandTests COMMAND PrimitiveCommandTests "${CMAKE_CURRENT_SOURCE_DIR}/commands")
endif()

if(GAMEENGINE_BUILD_TESTS)
    add_executable(AuditTests tests/AuditTests.cpp)
    target_link_libraries(AuditTests PRIVATE GameEngineCore)
    add_test(NAME AuditTests COMMAND AuditTests "${CMAKE_CURRENT_SOURCE_DIR}/commands")
endif()

# The time stepper is part of GameEngineCore; test without OpenGL/ImGui.
if(GAMEENGINE_BUILD_TESTS)
    add_executable(FixedStepTests tests/FixedStepTests.cpp)
    target_link_libraries(FixedStepTests PRIVATE GameEngineCore)
    add_test(NAME FixedStepTests COMMAND FixedStepTests)
endif()

# M0: scene data safety and backward-compatibility regression suite.
if(GAMEENGINE_BUILD_TESTS)
    add_executable(SceneSafetyTests tests/SceneSafetyTests.cpp)
    target_link_libraries(SceneSafetyTests PRIVATE GameEngineCore)
    add_test(NAME SceneSafetyTests COMMAND SceneSafetyTests "${CMAKE_CURRENT_SOURCE_DIR}/commands")
endif()

# Independent M0 review: keep safety regressions separate from application code.
if(GAMEENGINE_BUILD_TESTS)
    add_executable(M0IndependentReviewTests tests/M0IndependentReviewTests.cpp)
    target_link_libraries(M0IndependentReviewTests PRIVATE GameEngineCore)
    add_test(NAME M0IndependentReviewTests COMMAND M0IndependentReviewTests)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        add_executable(M0LinuxFaultInjectionTests tests/M0LinuxFaultInjectionTests.cpp)
        target_link_libraries(M0LinuxFaultInjectionTests PRIVATE GameEngineCore)
        add_test(NAME M0LinuxFaultInjectionTests COMMAND M0LinuxFaultInjectionTests)
    endif()
endif()

# M0 final-save behavior; deterministic injection covers both sides of publish.
if(GAMEENGINE_BUILD_TESTS)
    add_executable(M0FinalSaveTests tests/M0FinalSaveTests.cpp)
    target_link_libraries(M0FinalSaveTests PRIVATE GameEngineCore)
    add_test(NAME M0FinalSaveTests COMMAND M0FinalSaveTests)
endif()

if(GAMEENGINE_BUILD_TESTS AND CMAKE_SYSTEM_NAME STREQUAL "Linux")
    add_executable(M0LinuxCrashTests tests/M0LinuxCrashTests.cpp)
    target_link_libraries(M0LinuxCrashTests PRIVATE GameEngineCore)
    add_test(NAME M0LinuxCrashTests COMMAND M0LinuxCrashTests)
endif()

# Independent M0 audit: deterministic second external write during conflict resolution.
if(GAMEENGINE_BUILD_TESTS)
    add_executable(M0RollbackRaceTests tests/M0RollbackRaceTests.cpp)
    target_link_libraries(M0RollbackRaceTests PRIVATE GameEngineCore)
    add_test(NAME M0RollbackRaceTests COMMAND M0RollbackRaceTests)
endif()

foreach(m0_test M0RecoverySaveAsTests M0LockReuseTests M0HardLinkAliasTests)
  if(GAMEENGINE_BUILD_TESTS)
    add_executable(${m0_test} tests/${m0_test}.cpp)
    target_link_libraries(${m0_test} PRIVATE GameEngineCore)
    add_test(NAME ${m0_test} COMMAND ${m0_test})
  endif()
endforeach()
