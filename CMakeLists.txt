cmake_minimum_required(VERSION 3.22.1)
project(RustMCLibs LANGUAGES C)

if(NOT ANDROID)
    message(FATAL_ERROR "Use an Android NDK toolchain, e.g. cmake --preset android-x86_64")
endif()

set(BUILD_SHARED_LIBS ON)
set(GLFW_LIBRARY_TYPE SHARED)
set(GLFW_BUILD_ANDROID ON CACHE BOOL "" FORCE)
foreach(option X11 WAYLAND DOCS EXAMPLES TESTS)
    set(GLFW_BUILD_${option} OFF CACHE BOOL "" FORCE)
endforeach()
set(GLFW_INSTALL OFF CACHE BOOL "" FORCE)

add_subdirectory(modules/mojoexec)
add_subdirectory(modules/glfw)
target_compile_options(glfw PRIVATE -Wno-nullability-completeness)
install(TARGETS mojoexec glfw LIBRARY DESTINATION "apk/lib/${ANDROID_ABI}")

# Use a build-tree copy populated by Ant with generated JNI bindings. This lets
# CLion configure the native core without needing a Java build first.
set(RUSTMC_LWJGL2_DIR "" CACHE PATH "LWJGL 2 directory with generated JNI sources")
if(RUSTMC_LWJGL2_DIR)
    add_subdirectory("${RUSTMC_LWJGL2_DIR}/platform_build" lwjgl2)
    install(TARGETS lwjgl64 LIBRARY DESTINATION "lwjgl2/${ANDROID_ABI}")
endif()

option(RUSTMC_BUILD_LEGACY_AWT "Build the optional Java 8 AWT native bridge" OFF)
if(RUSTMC_BUILD_LEGACY_AWT)
    add_subdirectory(modules/legacy-awt)
endif()

option(RUSTMC_BUILD_SDL3 "Build the Android SDL3 backend for modern Minecraft" OFF)
if(RUSTMC_BUILD_SDL3)
    set(SDL_SHARED ON CACHE BOOL "" FORCE)
    set(SDL_STATIC OFF CACHE BOOL "" FORCE)
    set(SDL_CAMERA OFF CACHE BOOL "" FORCE)
    set(SDL_TESTS OFF CACHE BOOL "" FORCE)
    set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
    set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(SDL_INSTALL OFF CACHE BOOL "" FORCE)
    add_subdirectory(modules/sdl3)
    target_link_libraries(SDL3-shared PRIVATE mojoexec)
    install(TARGETS SDL3-shared LIBRARY DESTINATION "apk/lib/${ANDROID_ABI}")
    install(DIRECTORY modules/sdl3/jni_bindings/src/main/java/ DESTINATION apk/java
            FILES_MATCHING PATTERN "*.java")
    install(FILES modules/sdl3/LICENSE.txt DESTINATION notices RENAME LICENSE-sdl3)
endif()
