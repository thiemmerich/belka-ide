add_library(belka_backend STATIC
    agentbackend.h
    belkabackend.h belkabackend.cpp
    herdr/herdrprotocol.h herdr/herdrprotocol.cpp
    herdr/herdrclient.h herdr/herdrclient.cpp
    herdr/herdrimport.h herdr/herdrimport.cpp
    installedtools.h installedtools.cpp
)
target_include_directories(belka_backend PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(belka_backend PUBLIC Qt6::Core Qt6::Network belka_model belka_protocol)
