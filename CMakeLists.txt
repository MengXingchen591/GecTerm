cmake_minimum_required(VERSION 3.21)
project(GecTerm VERSION 1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

find_package(Qt6 REQUIRED COMPONENTS Widgets Network)

add_executable(GecTerm WIN32
    main.cpp
    mainwindow.cpp
    serialwin.cpp
    telnetclient.cpp
    terminalview.cpp
    zmodemsender.cpp
    codesidepanel.cpp
    statuspanel.cpp
)

target_link_libraries(GecTerm PRIVATE Qt6::Widgets Qt6::Network advapi32)

if(WIN32)
    target_compile_definitions(GecTerm PRIVATE UNICODE _UNICODE)
endif()
