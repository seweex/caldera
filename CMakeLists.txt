cmake_minimum_required(VERSION 3.25...4.3.0)

string(CONCAT CALDERA_PROJECT_DESCRIPTION
        "Caldera is an implementation of Vulkan Render Graph. "
        "It removes the need to manually manage barriers and simplifies resource state control. "
        "It is written on modern C++20")

project(caldera
        DESCRIPTION "${CALDERA_PROJECT_DESCRIPTION}"
        VERSION 0.0.1
        LANGUAGES CXX)

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

option(CALDERA_BUILD_TESTS "This option enables building of tests" ${PROJECT_IS_TOP_LEVEL})
option(CALDERA_BUILD_DOCS "This option enables building of docs" ${PROJECT_IS_TOP_LEVEL})
option(CALDERA_ENABLE_PCH "This option enables precompiled header" ON)

find_package(Vulkan REQUIRED)
find_package(VulkanMemoryAllocator REQUIRED)

add_subdirectory(render-graph)
target_compile_definitions(caldera-render-graph PUBLIC VULKAN_HPP_NO_EXCEPTIONS)

if (CALDERA_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif ()

if (CALDERA_BUILD_DOCS)
    add_subdirectory(docs)
endif ()