# Tests for belka_git are added with belka_add_test().
belka_add_test(tst_repository SOURCES tst_repository.cpp LIBS belka_git)
belka_add_test(tst_documentbuilder SOURCES tst_documentbuilder.cpp LIBS belka_git)
belka_add_test(tst_worktreescanner SOURCES tst_worktreescanner.cpp LIBS belka_git)
belka_add_test(tst_worktreediscovery SOURCES tst_worktreediscovery.cpp LIBS belka_git)
if(NOT WIN32)
    add_executable(bench_worktrees bench_worktrees.cpp)
    target_link_libraries(bench_worktrees PRIVATE belka_git)
endif()
