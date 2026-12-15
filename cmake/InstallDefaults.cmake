if(NOT EXISTS "${destination}")
    file(COPY_FILE "${CMAKE_CURRENT_LIST_DIR}/../src/engine/defaults.json" "${destination}")
endif()
