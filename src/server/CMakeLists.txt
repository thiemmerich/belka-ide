add_library(belka_server_core STATIC
    agentdetector.h agentdetector.cpp
    store.h store.cpp
    serverlog.h serverlog.cpp
    terminalsession.h terminalsession.cpp
    serverstate.h serverstate.cpp
    prsync.h prsync.cpp
    controlserver.h controlserver.cpp
)
target_include_directories(belka_server_core PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_compile_definitions(belka_server_core PUBLIC BELKA_VERSION="${PROJECT_VERSION}")
target_link_libraries(belka_server_core PUBLIC Qt6::Core Qt6::Network Qt6::Sql belka_protocol belka_terminal_core)
if(WIN32)
    target_sources(belka_server_core PRIVATE processinfo_win.h processinfo_win.cpp)
    target_link_libraries(belka_server_core PRIVATE shell32)
endif()

add_executable(belka-server main.cpp attach.h attach.cpp)
target_link_libraries(belka-server PRIVATE belka_server_core)
qt_add_translations(belka-server
    TS_FILES ${CMAKE_SOURCE_DIR}/translations/belka_en.ts ${CMAKE_SOURCE_DIR}/translations/belka_pt_BR.ts
    RESOURCE_PREFIX /i18n)
if(APPLE)
    set_target_properties(belka-server PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/src/app/belka-ide.app/Contents/MacOS")
else()
    set_target_properties(belka-server PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/src/app")
endif()

include(GNUInstallDirs)
if(APPLE)
    install(TARGETS belka-server RUNTIME DESTINATION "Belka IDE.app/Contents/MacOS")
else()
    install(TARGETS belka-server RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
endif()
