cmake_minimum_required(VERSION 3.20)
project(HwidSpooferLoader)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_executable(loader
    main.cpp
    scm.cpp
    testsign.cpp
    seeds.cpp
    byovd.cpp
    session.cpp
)

target_compile_definitions(loader PRIVATE
    _WIN32_WINNT=0x0A00
    UNICODE
    _UNICODE
)

target_link_libraries(loader PRIVATE
    ntdll
    bcrypt
    advapi32
    shell32
)

if(MSVC)
    target_compile_options(loader PRIVATE /W4 /WX- /EHsc)
endif()
