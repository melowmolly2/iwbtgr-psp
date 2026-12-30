cmake_minimum_required(VERSION 3.14)
project(iwbtgr_psp LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 14)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_executable(iwbtgr_psp
    src/main.cpp
    src/core/assets.cpp
    src/core/bosses.cpp
    src/core/bot.cpp
    src/core/collision.cpp
    src/core/engine.cpp
    src/core/tas.cpp
    src/platform/psp_platform.cpp
)

target_compile_definitions(iwbtgr_psp PRIVATE IWBTGR_PLATFORM_PSP)
target_compile_options(iwbtgr_psp PRIVATE -O2 -Wall -Wextra -fno-exceptions -fno-rtti)

target_link_libraries(iwbtgr_psp PRIVATE
    pspgu
    pspgum
    pspdisplay
    pspge
    pspctrl
    psppower
    pspaudio
    pspdebug
    vorbisfile
    vorbis
    ogg
    m
)

if(PLATFORM_PSP)
    create_pbp_file(
        TARGET iwbtgr_psp
        TITLE "IWBTG: Remastered 1.5.3"
        BUILD_PRX
    )
endif()
