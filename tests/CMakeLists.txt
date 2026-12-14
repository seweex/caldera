include(FetchContent)

FetchContent_Declare(
        googletest
        GIT_REPOSITORY https://github.com/google/googletest.git
        GIT_TAG v1.15.2
        EXCLUDE_FROM_ALL
)

set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)

FetchContent_MakeAvailable(googletest)

add_executable(caldera-unit-tests
        ${CMAKE_CURRENT_LIST_DIR}/src/unit/command_buffer_distributor.cpp
        ${CMAKE_CURRENT_LIST_DIR}/src/unit/graph_declarator.cpp
        ${CMAKE_CURRENT_LIST_DIR}/src/unit/pass_declarator.cpp
        ${CMAKE_CURRENT_LIST_DIR}/src/unit/render_graph.cpp
        ${CMAKE_CURRENT_LIST_DIR}/src/unit/resource_id.cpp
        ${CMAKE_CURRENT_LIST_DIR}/src/unit/resource_map.cpp
        ${CMAKE_CURRENT_LIST_DIR}/src/unit/resource_state_manager.cpp
        ${CMAKE_CURRENT_LIST_DIR}/src/unit/user_context.cpp
        ${CMAKE_CURRENT_LIST_DIR}/src/unit/access_resolver.cpp
        ${CMAKE_CURRENT_LIST_DIR}/src/unit/touch_translator.cpp
        ${CMAKE_CURRENT_LIST_DIR}/src/unit/graph_allocator.cpp
        ${CMAKE_CURRENT_LIST_DIR}/src/vma_impl.cpp
)

add_executable(caldera-integration-tests
        ${CMAKE_CURRENT_LIST_DIR}/src/integration/compilation.cpp
        ${CMAKE_CURRENT_LIST_DIR}/src/integration/allocations.cpp
        ${CMAKE_CURRENT_LIST_DIR}/src/integration/render_graph.cpp
        ${CMAKE_CURRENT_LIST_DIR}/src/integration/e2e.cpp
        ${CMAKE_CURRENT_LIST_DIR}/src/vma_impl.cpp
)

target_link_libraries(caldera-unit-tests PRIVATE
        GTest::gtest_main
        caldera-render-graph
)

target_link_libraries(caldera-integration-tests PRIVATE
        GTest::gtest_main
        caldera-render-graph
)

set_target_properties(caldera-unit-tests PROPERTIES
        CXX_STANDARD 23
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
)

set_target_properties(caldera-integration-tests PROPERTIES
        CXX_STANDARD 23
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
)

target_include_directories(caldera-integration-tests PRIVATE
    ${CMAKE_SOURCE_DIR}/render-graph/src)

include(GoogleTest)
gtest_discover_tests(caldera-unit-tests)
gtest_discover_tests(caldera-integration-tests)