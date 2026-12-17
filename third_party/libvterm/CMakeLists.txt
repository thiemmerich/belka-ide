# libvterm is not in vcpkg: pinned upstream commit; change the commit and SHA256 together.
include(FetchContent)

set(BELKA_LIBVTERM_COMMIT 9d6d2112335080312ef8c36667fa717ded4f7daf)
FetchContent_Declare(belka_libvterm_src
    URL https://github.com/neovim/libvterm/archive/${BELKA_LIBVTERM_COMMIT}.tar.gz
    URL_HASH SHA256=08827df2eec047797aa8807c5213636aa76b75a0822f1286b876d30a917d043a
)
FetchContent_MakeAvailable(belka_libvterm_src)

set(vt ${belka_libvterm_src_SOURCE_DIR})

find_program(BELKA_PERL perl REQUIRED)
foreach(table DECdrawing uk)
    if(NOT EXISTS ${vt}/src/encoding/${table}.inc)
        execute_process(
            COMMAND ${BELKA_PERL} -CSD ${vt}/tbl2inc_c.pl ${vt}/src/encoding/${table}.tbl
            OUTPUT_FILE ${vt}/src/encoding/${table}.inc
            RESULT_VARIABLE result
        )
        if(NOT result EQUAL 0)
            message(FATAL_ERROR "tbl2inc_c.pl failed for ${table}.tbl")
        endif()
    endif()
endforeach()

add_library(belka_vterm STATIC
    ${vt}/src/encoding.c
    ${vt}/src/keyboard.c
    ${vt}/src/mouse.c
    ${vt}/src/parser.c
    ${vt}/src/pen.c
    ${vt}/src/screen.c
    ${vt}/src/state.c
    ${vt}/src/unicode.c
    ${vt}/src/vterm.c
)
target_include_directories(belka_vterm PUBLIC ${vt}/include PRIVATE ${vt}/src)
target_compile_definitions(belka_vterm PRIVATE _CRT_SECURE_NO_WARNINGS)
if(MSVC)
    target_compile_options(belka_vterm PRIVATE /W3)
endif()
