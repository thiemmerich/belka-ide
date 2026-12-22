add_library(belka_protocol STATIC
    protocol.h protocol.cpp
    winsecurity.h winsecurity.cpp
)
target_include_directories(belka_protocol PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(belka_protocol PUBLIC Qt6::Core Qt6::Network)
if(WIN32)
    target_link_libraries(belka_protocol PUBLIC advapi32)
endif()
