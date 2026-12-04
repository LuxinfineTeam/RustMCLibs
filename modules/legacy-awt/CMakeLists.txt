cmake_minimum_required(VERSION 3.22.1)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    project(RustMCLegacyAWT LANGUAGES C)
endif()

if(NOT ANDROID)
    message(FATAL_ERROR "legacy-awt requires the Android NDK toolchain")
endif()

add_library(mojoawt SHARED
    native/awt/awt.c
    native/awt/awt_window.c
    native/awt/awt_util.c
    native/awt/awt_input.c
    native/awt/awt_clipboard.c
    native/awt/awt_mapper.c
)
target_link_libraries(mojoawt PRIVATE android log)

# Give xawt a DT_NEEDED for OpenJDK's libawt_headless.so. This empty
# link-time stand-in must never replace the real library in the runtime.
add_library(legacy_awt_headless_stub SHARED native/awt_xawt/dummy.c)
set_target_properties(legacy_awt_headless_stub PROPERTIES OUTPUT_NAME awt_headless)
add_library(awt_xawt SHARED native/awt_xawt/xawt_fake.c)
target_link_libraries(awt_xawt PRIVATE legacy_awt_headless_stub)

install(TARGETS mojoawt awt_xawt LIBRARY DESTINATION "native/${ANDROID_ABI}")
