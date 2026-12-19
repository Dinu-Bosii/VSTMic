if(NOT EXISTS "${destination}")
    file(COPY_FILE "${CMAKE_CURRENT_LIST_DIR}/../src/config/defaults.json" "${destination}")
endif()
