cmake_minimum_required(VERSION 3.21)

project(hazkey-windows VERSION 0.2.1 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_SKIP_INSTALL_ALL_DEPENDENCY TRUE)

# The Linux fcitx5 add-on is intentionally not built on Windows.
# It is replaced by the native TSF input processor in windows-ime/.
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../hazkey-server ${CMAKE_CURRENT_BINARY_DIR}/hazkey-server)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../windows-ime ${CMAKE_CURRENT_BINARY_DIR}/windows-ime)
