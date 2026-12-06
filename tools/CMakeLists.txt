cmake_minimum_required(VERSION 3.20)
project(HwidSpooferTools)
set(CMAKE_CXX_STANDARD 17)

add_executable(toggle toggle.cpp)
add_executable(backup backup.cpp)

foreach(target toggle backup)
    target_compile_definitions(${target} PRIVATE _WIN32_WINNT=0x0A00 UNICODE _UNICODE)
    target_link_libraries(${target} PRIVATE shell32 advapi32)
    target_compile_options(${target} PRIVATE /W3 /WX- /EHsc)
endforeach()
