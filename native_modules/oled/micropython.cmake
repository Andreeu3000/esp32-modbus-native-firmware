add_library(usermod_oled INTERFACE)
target_sources(usermod_oled INTERFACE
    ${CMAKE_CURRENT_LIST_DIR}/modoled.c
)
target_link_libraries(usermod INTERFACE usermod_oled)
