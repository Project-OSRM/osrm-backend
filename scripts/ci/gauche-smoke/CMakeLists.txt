cmake_minimum_required(VERSION 3.20)
project(gauche-smoke LANGUAGES CXX)

find_package(gauche CONFIG REQUIRED)
get_target_property(gauche_type gauche::gauche_cpp TYPE)
if(NOT gauche_type STREQUAL "SHARED_LIBRARY")
  message(FATAL_ERROR "Expected a shared gauche library")
endif()

add_executable(gauche-smoke main.cpp)
target_link_libraries(gauche-smoke PRIVATE gauche::gauche_cpp)
