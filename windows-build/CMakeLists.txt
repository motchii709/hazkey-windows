cmake_minimum_required(VERSION 3.21)

project(hazkey-windows VERSION 0.2.1 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_SKIP_INSTALL_ALL_DEPENDENCY TRUE)

# The Linux fcitx5 add-on is intentionally not built on Windows.
# It is replaced by the native TSF input processor in windows-ime/.
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../hazkey-server ${CMAKE_CURRENT_BINARY_DIR}/hazkey-server)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../windows-ime ${CMAKE_CURRENT_BINARY_DIR}/windows-ime)

# Windows 配布物は bin/ に IME DLL とサーバー、share/hazkey/ に辞書を置く。
install(PROGRAMS
    "${CMAKE_CURRENT_BINARY_DIR}/hazkey-server/swift-build/release/hazkey-server.exe"
    DESTINATION bin)

install(DIRECTORY
    "${CMAKE_CURRENT_SOURCE_DIR}/../hazkey-server/azooKey_dictionary_storage/Dictionary"
    DESTINATION share/hazkey)

install(FILES
    "${CMAKE_CURRENT_SOURCE_DIR}/../hazkey-server/azooKey_emoji_dictionary_storage/EmojiDictionary/emoji_all_E16.0.txt"
    DESTINATION share/hazkey)
