add_library(belka_model STATIC
    modeltypes.h modeltypes.cpp
)
target_include_directories(belka_model PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(belka_model PUBLIC Qt6::Core)
