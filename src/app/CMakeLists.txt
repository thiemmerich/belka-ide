add_library(belka_app STATIC
    icons.h icons.cpp
    toolrail.h toolrail.cpp
    topbar.h topbar.cpp
    frameless.h frameless.cpp
    island.h island.cpp
    dialogframe.h dialogframe.cpp
    namedialog.h namedialog.cpp
    mcpsetup.h mcpsetup.cpp
    settingsview.h settingsview.cpp
    ${CMAKE_SOURCE_DIR}/resources/belka.qrc
    consoleview.h consoleview.cpp
    foldertrust.h foldertrust.cpp
    gittoolview.h gittoolview.cpp
    mainwindow.h mainwindow.cpp
    newagentdialog.h newagentdialog.cpp
    importdialog.h importdialog.cpp
    spaceconfigdialog.h spaceconfigdialog.cpp
    closespacedialog.h closespacedialog.cpp
    splashscreen.h splashscreen.cpp
    noteitem.h noteitem.cpp
    noteread.h noteread.cpp
    boardview.h boardview.cpp
    activityview.h activityview.cpp
    prsview.h prsview.cpp
    prsstyle.h
    issuesview.h issuesview.cpp
    prsfilesview.h prsfilesview.cpp
    prsthreadsview.h prsthreadsview.cpp
    prscommitsview.h prscommitsview.cpp
    agentinstructions.h agentinstructions.cpp
    messagedialog.h messagedialog.cpp
    serverrestart.h serverrestart.cpp
    newspacedialog.h newspacedialog.cpp
    menustyle.h menustyle.cpp
    language.h language.cpp
    markdown.h markdown.cpp
)
qt_add_translations(belka_app
    TS_FILES ${CMAKE_SOURCE_DIR}/translations/belka_en.ts ${CMAKE_SOURCE_DIR}/translations/belka_pt_BR.ts
    RESOURCE_PREFIX /i18n)

target_include_directories(belka_app PUBLIC ${CMAKE_SOURCE_DIR}/src ${CMAKE_SOURCE_DIR}/src/app)
target_link_libraries(belka_app PUBLIC Qt6::Widgets Qt6::Svg Qt6::Concurrent belka_backend belka_terminal belka_git belka_diff belka_review belka_theme)

add_executable(belka-ide main.cpp)
target_link_libraries(belka-ide PRIVATE belka_app)
target_compile_definitions(belka-ide PRIVATE BELKA_VERSION="${PROJECT_VERSION}")

if(WIN32)
    set_target_properties(belka-ide PROPERTIES WIN32_EXECUTABLE TRUE)
endif()

if(APPLE)
    set_target_properties(belka-ide PROPERTIES
        MACOSX_BUNDLE TRUE
        MACOSX_BUNDLE_BUNDLE_NAME "Belka IDE"
        MACOSX_BUNDLE_GUI_IDENTIFIER "io.github.thiemmerich.belka-ide"
        MACOSX_BUNDLE_ICON_FILE belka-ide.icns
        MACOSX_BUNDLE_BUNDLE_VERSION ${PROJECT_VERSION}
        MACOSX_BUNDLE_SHORT_VERSION_STRING ${PROJECT_VERSION})
    set(BELKA_ICNS ${CMAKE_SOURCE_DIR}/packaging/macos/belka-ide.icns)
    if(EXISTS ${BELKA_ICNS})
        target_sources(belka-ide PRIVATE ${BELKA_ICNS})
        set_source_files_properties(${BELKA_ICNS} PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
    endif()
endif()

include(GNUInstallDirs)
install(TARGETS belka-ide RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR} BUNDLE DESTINATION .)
install(FILES ${CMAKE_SOURCE_DIR}/packaging/belka-ide.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES ${CMAKE_SOURCE_DIR}/assets/logo-classico.svg RENAME belka-ide.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
