cmake_minimum_required(VERSION 3.16)
project(release_consumer LANGUAGES C CXX)

add_subdirectory(../thirdparty/termage termage-build)

add_executable(release-cmake-consumer main.cpp)
target_compile_features(release-cmake-consumer PRIVATE cxx_std_20)
target_compile_options(release-cmake-consumer PRIVATE -Wall -Wextra -Werror)
target_link_libraries(release-cmake-consumer PRIVATE termage::termage)
