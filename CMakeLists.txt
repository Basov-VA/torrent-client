cmake_minimum_required(VERSION 3.16)
project(torrent_client CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_compile_options(-fsanitize=thread)
add_link_options(-fsanitize=thread)

find_package(OpenSSL REQUIRED)
include_directories(${OPENSSL_INCLUDE_DIR})

include(FetchContent)

set(CPR_USE_SYSTEM_CURL ON)
FetchContent_Declare(cpr GIT_REPOSITORY https://github.com/libcpr/cpr.git
        GIT_TAG 0817715923c9705e68994eb52ef9df3f6845beba)
FetchContent_MakeAvailable(cpr)

# Указываем правильные пути к исходным файлам
add_executable(
    ${PROJECT_NAME}
    CLI/main.cpp                    # main.cpp теперь в папке CLI
    core/peer_connect.cpp
    core/peer_connect.h
    core/tcp_connect.cpp
    core/tcp_connect.h
    core/torrent_tracker.cpp
    core/torrent_tracker.h
    core/torrent_file.cpp
    core/torrent_file.h
    core/bencode.cpp
    core/bencode.h
    core/message.cpp
    core/message.h
    core/byte_tools.h
    core/byte_tools.cpp
    core/piece_storage.cpp
    core/piece_storage.h
    core/piece.cpp
    core/piece.h
    core/thread_safe_io.h
    core/thread_safe_io.cpp
)

# Добавляем include директории
target_include_directories(${PROJECT_NAME} PRIVATE core)
target_link_libraries(${PROJECT_NAME} PUBLIC ${OPENSSL_LIBRARIES} cpr::cpr)