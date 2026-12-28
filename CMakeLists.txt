cmake_minimum_required(VERSION 3.16)
project(luajit_decomp VERSION 0.1.0 LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

option(ENABLE_SANITIZERS "Enable ASan and UBSan on GCC/Clang" OFF)

set(CORE_SOURCES
    csrc/common.c
    csrc/lj_parser.c
    csrc/lj_cfg.c
    csrc/lj_ir.c
    csrc/lj_emit.c
)

add_library(luajit_decomp_core STATIC ${CORE_SOURCES})
target_include_directories(luajit_decomp_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/csrc)

if(MSVC)
    target_compile_options(luajit_decomp_core PRIVATE /W4 /WX /D_CRT_SECURE_NO_WARNINGS)
else()
    target_compile_options(luajit_decomp_core PRIVATE -Wall -Wextra -Wshadow -Wformat=2 -Werror)
    if(ENABLE_SANITIZERS)
        target_compile_options(luajit_decomp_core PUBLIC -fsanitize=address,undefined -fno-omit-frame-pointer)
        target_link_options(luajit_decomp_core PUBLIC -fsanitize=address,undefined)
    endif()
endif()

if(WIN32)
    target_link_libraries(luajit_decomp_core PUBLIC shell32)
else()
    target_link_libraries(luajit_decomp_core PUBLIC m)
endif()

add_executable(luac_decomp csrc/main.c)
target_link_libraries(luac_decomp PRIVATE luajit_decomp_core)

add_executable(luac_diag csrc/diag_main.c)
target_link_libraries(luac_diag PRIVATE luajit_decomp_core)

if(MSVC)
    target_compile_options(luac_decomp PRIVATE /W4 /WX /D_CRT_SECURE_NO_WARNINGS)
    target_compile_options(luac_diag PRIVATE /W4 /WX /D_CRT_SECURE_NO_WARNINGS)
else()
    target_compile_options(luac_decomp PRIVATE -Wall -Wextra -Wshadow -Wformat=2 -Werror)
    target_compile_options(luac_diag PRIVATE -Wall -Wextra -Wshadow -Wformat=2 -Werror)
endif()

include(CTest)
if(BUILD_TESTING)
    add_executable(test_c_unit tests/test_c_unit.c)
    target_link_libraries(test_c_unit PRIVATE luajit_decomp_core)
    if(MSVC)
        target_compile_options(test_c_unit PRIVATE /W4 /WX /D_CRT_SECURE_NO_WARNINGS)
    else()
        target_compile_options(test_c_unit PRIVATE -Wall -Wextra -Wshadow -Wformat=2 -Werror)
    endif()
    add_test(NAME c_unit COMMAND test_c_unit)
endif()

install(TARGETS luac_decomp luac_diag RUNTIME DESTINATION bin)
