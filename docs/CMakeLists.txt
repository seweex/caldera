find_package(Doxygen OPTIONAL_COMPONENTS dot)

if (DOXYGEN_FOUND)
    set(CALDERA_DOXYFILE_IN "${PROJECT_SOURCE_DIR}/docs/Doxyfile.in")
    set(CALDERA_DOXYFILE_OUT "${PROJECT_BINARY_DIR}/Doxyfile")

    configure_file(${CALDERA_DOXYFILE_IN} ${CALDERA_DOXYFILE_OUT} @ONLY)

    add_custom_target(caldera-docs
        COMMAND ${DOXYGEN_EXECUTABLE} ${CALDERA_DOXYFILE_OUT}
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
        COMMENT "Generating Doxygen docs..."
        VERBATIM)

    if(NOT DOXYGEN_DOT_FOUND)
        message(NOTICE "Graphviz (dot) wasn't found")
    endif()
else()
    message(FATAL_ERROR "Doxygen wasn't found")
endif ()
