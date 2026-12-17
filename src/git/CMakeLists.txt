add_library(belka_git STATIC
    gittypes.h
    repository.h repository.cpp
    documentbuilder.h documentbuilder.cpp
    worktreescanner.h worktreescanner.cpp
    worktreediscovery.h worktreediscovery.cpp
)
target_include_directories(belka_git PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(belka_git PUBLIC Qt6::Core belka_diff PRIVATE Qt6::Concurrent belka_libgit2)
