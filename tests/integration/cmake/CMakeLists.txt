cmake_minimum_required(VERSION 3.16)
project(termage_integration LANGUAGES C CXX)

add_subdirectory(../thirdparty/termage termage-build)

add_executable(cmake-integration main.cpp)
target_compile_features(cmake-integration PRIVATE cxx_std_20)
target_compile_options(cmake-integration PRIVATE -Wall -Wextra -Werror)
target_link_libraries(cmake-integration PRIVATE termage::termage)
