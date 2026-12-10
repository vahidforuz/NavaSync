add_executable(navasync-cli navasync_cli/main.cpp)
target_link_libraries(navasync-cli PRIVATE NavaSync::core navasync_warnings)
