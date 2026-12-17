if(WIN32)
    set(belka_pty_source pty_win.cpp)
else()
    set(belka_pty_source pty.cpp)
endif()

add_library(belka_terminal_core STATIC
    pty.h ${belka_pty_source}
    terminalscreen.h terminalscreen.cpp
)
target_include_directories(belka_terminal_core PUBLIC ${CMAKE_SOURCE_DIR}/src)
set(belka_terminal_platform_libs "")
if(NOT WIN32)
    set(belka_terminal_platform_libs util)
endif()
target_link_libraries(belka_terminal_core PUBLIC Qt6::Core PRIVATE belka_vterm ${belka_terminal_platform_libs})

add_library(belka_terminal STATIC
    terminalwidget.h terminalwidget.cpp
)
target_include_directories(belka_terminal PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(belka_terminal PUBLIC Qt6::Widgets belka_terminal_core PRIVATE belka_vterm)
