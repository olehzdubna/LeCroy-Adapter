# The scope's screen on the J721E host (BeagleBone AI-64), docs/20 §7: an LC-series style display in Qt6, driven by
# the front panel's keys and knobs from the adapter's panel port over the USB link. The settings, time base and
# frame requests are the portable ui core (sw/ui); the menus and the drawing are here.
#   cmake -S sw/scopegui -B sw/scopegui/build && cmake --build sw/scopegui/build
#   sw/scopegui/build/scopegui --help
cmake_minimum_required(VERSION 3.16)
project(scopegui LANGUAGES C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_AUTOMOC ON)
if(NOT CMAKE_BUILD_TYPE)
	set(CMAKE_BUILD_TYPE Release)
endif()
find_package(Qt6 REQUIRED COMPONENTS Widgets Network)

set(UI ${CMAKE_CURRENT_SOURCE_DIR}/../ui)
set(PANEL ${CMAKE_CURRENT_SOURCE_DIR}/../panel)
add_executable(scopegui
	main.cpp scope.cpp scope.h lcscreen.cpp lcscreen.h panellink.cpp panellink.h
	${UI}/ui.c ${UI}/ui_draw.c ${UI}/font_8x16.c ${UI}/font_6x12.c ${UI}/wave_sim.c ${PANEL}/fp_map.c)
target_include_directories(scopegui PRIVATE ${UI} ${PANEL})
target_compile_options(scopegui PRIVATE -Wall -Wextra)
target_link_libraries(scopegui PRIVATE Qt6::Widgets Qt6::Network m)
install(TARGETS scopegui RUNTIME DESTINATION bin)
