add_library(usermod_modbus INTERFACE)
target_sources(usermod_modbus INTERFACE
    ${CMAKE_CURRENT_LIST_DIR}/modmodbus.c
)
target_link_libraries(usermod INTERFACE usermod_modbus)
