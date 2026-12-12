cmake_minimum_required(VERSION 3.20)
project(SA.Randomizer CXX)

# GTA SA is a 32-bit game: configure with -A Win32.
if(NOT CMAKE_SIZEOF_VOID_P EQUAL 4)
  message(FATAL_ERROR "SA.Randomizer must be built as 32-bit (use: cmake -A Win32)")
endif()

add_library(SA.Randomizer SHARED src/main.cpp src/undo.cpp src/chaos.cpp src/zones.cpp src/safety.cpp src/objects.cpp src/menu.cpp src/hud.cpp src/modes.cpp src/survival.cpp)
set_target_properties(SA.Randomizer PROPERTIES SUFFIX ".asi" PREFIX "" CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON)
target_compile_definitions(SA.Randomizer PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
if(MSVC)
  target_compile_options(SA.Randomizer PRIVATE /W4 /MT$<$<CONFIG:Debug>:d>)
endif()
