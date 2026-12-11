cmake_minimum_required(VERSION 3.21)
project(android_viewer LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(NOT ANDROID)
  message(FATAL_ERROR "android_viewer requires the Android NDK toolchain (ANDROID_ABI=arm64-v8a).")
endif()

# Allow building this example standalone as long as gracia::sdk is provided.
get_filename_component(SDK_ROOT "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
include("${SDK_ROOT}/cmake/CPM.cmake")
if(NOT TARGET gracia_demo_common)
  add_subdirectory("${SDK_ROOT}/examples/common" "${CMAKE_CURRENT_BINARY_DIR}/common")
endif()

CPMAddPackage(
  NAME imgui
  URL "file://${SDK_ROOT}/deps/imgui-1.90.9.zip"
  DOWNLOAD_ONLY YES
)

# Dear ImGui core + Android/Vulkan backends (resolved through volk).
add_library(imgui STATIC
  "${imgui_SOURCE_DIR}/imgui.cpp"
  "${imgui_SOURCE_DIR}/imgui_draw.cpp"
  "${imgui_SOURCE_DIR}/imgui_tables.cpp"
  "${imgui_SOURCE_DIR}/imgui_widgets.cpp"
  "${imgui_SOURCE_DIR}/backends/imgui_impl_android.cpp"
  "${imgui_SOURCE_DIR}/backends/imgui_impl_vulkan.cpp"
)
target_include_directories(imgui PUBLIC
  "${imgui_SOURCE_DIR}" "${imgui_SOURCE_DIR}/backends")
target_link_libraries(imgui PUBLIC volk Vulkan::Headers android)
target_compile_definitions(imgui PUBLIC
  VK_NO_PROTOTYPES IMGUI_IMPL_VULKAN_NO_PROTOTYPES)

set(ANDROID_GLUE_DIR "${ANDROID_NDK}/sources/android/native_app_glue")
if(NOT EXISTS "${ANDROID_GLUE_DIR}/android_native_app_glue.c")
  message(FATAL_ERROR "android_native_app_glue not found in ${ANDROID_GLUE_DIR}")
endif()

add_library(android_viewer SHARED
  src/main.cpp
  src/vk_context.cpp
  src/android_viewer.cpp
  src/overlay.cpp
  "${ANDROID_GLUE_DIR}/android_native_app_glue.c"
)

target_include_directories(android_viewer PRIVATE "${ANDROID_GLUE_DIR}")

target_link_libraries(android_viewer PRIVATE
  gracia_demo_common
  imgui
  android
  log
)

target_compile_definitions(android_viewer PRIVATE IMGUI_IMPL_VULKAN_NO_PROTOTYPES)

# NativeActivity looks up ANativeActivity_onCreate by name via dlsym.
target_link_options(android_viewer PRIVATE -u ANativeActivity_onCreate)

set_target_properties(android_viewer PROPERTIES
  LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib/${ANDROID_ABI}")

# Put libgracia_sdk.so next to libandroid_viewer.so so an APK picks up both.
add_custom_command(TARGET android_viewer POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_if_different
    "$<TARGET_FILE:gracia::sdk>" "$<TARGET_FILE_DIR:android_viewer>"
  COMMENT "Copying libgracia_sdk.so next to libandroid_viewer.so")
