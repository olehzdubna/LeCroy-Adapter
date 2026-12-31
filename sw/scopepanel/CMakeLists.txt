# Desktop mock-up of the 93xx front panel and screen (docs/20): the portable screen core (sw/ui) in a Qt6 window,
# fed by the adapter's wave port or by the built-in simulator.
#   cmake -S sw/scopepanel -B sw/scopepanel/build && cmake --build sw/scopepanel/build
cmake_minimum_required(VERSION 3.16)
project(scopepanel LANGUAGES C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_AUTOMOC ON)
find_package(Qt6 REQUIRED COMPONENTS Widgets Network)

set(UI ${CMAKE_CURRENT_SOURCE_DIR}/../ui)
set(PANEL ${CMAKE_CURRENT_SOURCE_DIR}/../panel)
set(MATH ${CMAKE_CURRENT_SOURCE_DIR}/../math)
add_executable(scopepanel
	main.cpp mainwindow.cpp mainwindow.h panel.cpp panel.h screen.cpp screen.h link.cpp link.h
	${UI}/ui.c ${UI}/autoset.c ${UI}/ui_draw.c ${UI}/font_8x16.c ${UI}/font_6x12.c ${UI}/wave_sim.c ${PANEL}/fp_map.c
	${MATH}/wmeas.c)
target_include_directories(scopepanel PRIVATE ${UI} ${PANEL} ${MATH})
target_compile_options(scopepanel PRIVATE -Wall -Wextra)
target_link_libraries(scopepanel PRIVATE Qt6::Widgets Qt6::Network m)
