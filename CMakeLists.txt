cmake_minimum_required(VERSION 3.21)
project(FileExchangeDesktop VERSION 0.2.3 LANGUAGES CXX)

if(NOT WIN32)
    message(FATAL_ERROR "File Exchange Desktop requires Windows")
endif()

find_package(Qt6 REQUIRED COMPONENTS Core Widgets)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "$<1:${CMAKE_BINARY_DIR}/bin>")

add_executable(FileExchangeControl WIN32 control/main.cpp)
target_compile_features(FileExchangeControl PRIVATE cxx_std_17)
target_link_libraries(FileExchangeControl PRIVATE Qt6::Widgets)

add_executable(FileExchangeSession control/session.cpp)
target_compile_features(FileExchangeSession PRIVATE cxx_std_17)
target_link_libraries(FileExchangeSession PRIVATE Qt6::Core bcrypt)
add_dependencies(FileExchangeControl FileExchangeSession)

add_executable(FileExchangeServer server/main.cpp server/read_backend.cpp)
target_compile_features(FileExchangeServer PRIVATE cxx_std_17)
target_link_libraries(FileExchangeServer PRIVATE Qt6::Core)
