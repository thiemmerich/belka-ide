add_executable(belka-terminal-demo terminal_demo.cpp)
target_link_libraries(belka-terminal-demo PRIVATE belka_terminal)

add_executable(belka-diff-demo diff_demo.cpp)
target_link_libraries(belka-diff-demo PRIVATE belka_app belka_diff)

add_executable(belka-unified-demo unified_demo.cpp)
target_link_libraries(belka-unified-demo PRIVATE belka_diff)

if(NOT WIN32)
    add_executable(belka-termbench termbench/termbench.cpp)
    target_link_libraries(belka-termbench PRIVATE belka_app Qt6::Test)
endif()
