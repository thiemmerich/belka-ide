add_library(belka_herdr STATIC
    herdrtypes.h herdrtypes.cpp
    herdrclient.h herdrclient.cpp
)
target_include_directories(belka_herdr PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(belka_herdr PUBLIC Qt6::Core Qt6::Network belka_model)
