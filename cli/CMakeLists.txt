cmake_minimum_required(VERSION 3.20)
project(HwidSpooferCli)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_definitions(-D_WIN32_WINNT=0x0A00 -DUNICODE -D_UNICODE)

if(MSVC)
    add_compile_options(/W4 /WX- /EHsc)
endif()

add_executable(spoofer
    main.cpp
    ui.cpp
    registry.cpp
    mac.cpp
    storage.cpp
    volume.cpp
    mft.cpp
    bootguid.cpp
    ipv6.cpp
    process.cpp
    backup.cpp
)

target_link_libraries(spoofer PRIVATE
    setupapi
    ntdll
    ws2_32
    iphlpapi
    ole32
    oleaut32
    wbemuuid
    bcrypt
    shell32
    advapi32
    cfgmgr32
    shlwapi
)
