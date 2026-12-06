cmake_minimum_required(VERSION 3.21)

project(hazkey-windows-ime LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(HazkeyIME SHARED
    src/HazkeyProtocol.cpp
    src/HazkeyClient.cpp
    src/CandidateWindow.cpp
    src/HazkeyTextService.cpp
    src/dllmain.cpp
    hazkey.def
)

target_include_directories(HazkeyIME PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_definitions(HazkeyIME PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_link_libraries(HazkeyIME PRIVATE uuid.lib comctl32.lib gdi32.lib user32.lib advapi32.lib ws2_32.lib)

set_target_properties(HazkeyIME PROPERTIES OUTPUT_NAME "hazkey")

install(TARGETS HazkeyIME RUNTIME DESTINATION bin)
install(FILES
    ${CMAKE_CURRENT_SOURCE_DIR}/install.bat
    ${CMAKE_CURRENT_SOURCE_DIR}/uninstall.bat
    DESTINATION bin)
