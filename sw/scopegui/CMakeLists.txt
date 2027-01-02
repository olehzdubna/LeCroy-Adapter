# The scope's screen on the J721E host (BeagleBone AI-64), docs/20 §7: an LC-series style display in Qt6, driven by
# the front panel's keys and knobs from the adapter's panel port over the USB link, with the LC584's frames from its
# wave port. The settings, time base and frame requests are the portable ui core (sw/ui); the menus and the drawing
# are here, the adapter link is the panel mock-up's (sw/scopepanel/link.cpp), the traces A-D are sw/math. The screen is a QOpenGLWindow,
# so the drawing runs on the GPU (OpenGL ES on the AI-64).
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
find_package(Qt6 REQUIRED COMPONENTS Gui OpenGL Network)

set(UI ${CMAKE_CURRENT_SOURCE_DIR}/../ui)
set(PANEL ${CMAKE_CURRENT_SOURCE_DIR}/../panel)
set(MATH ${CMAKE_CURRENT_SOURCE_DIR}/../math)
add_executable(scopegui
	main.cpp scope.cpp scope.h adapter.cpp traces.cpp menus.cpp setup.cpp demod.cpp gamma.cpp gamma.h measure.cpp persist.cpp panelboard.cpp panelboard.h status.cpp lcscreen.cpp lcscreen.h panellink.cpp panellink.h splash.cpp splash.h
	${CMAKE_CURRENT_SOURCE_DIR}/../scopepanel/link.cpp ${CMAKE_CURRENT_SOURCE_DIR}/../scopepanel/link.h
	${UI}/ui.c ${UI}/autoset.c ${UI}/ddcci.c ${UI}/ui_draw.c ${UI}/font_8x16.c ${UI}/font_6x12.c ${UI}/wave_sim.c ${PANEL}/fp_map.c
	${MATH}/fft.c ${MATH}/wmath.c ${MATH}/wmeas.c ${MATH}/demod.c ${MATH}/wpers.c)
target_include_directories(scopegui PRIVATE ${UI} ${PANEL} ${MATH})
target_compile_options(scopegui PRIVATE -Wall -Wextra)
target_link_libraries(scopegui PRIVATE Qt6::Gui Qt6::OpenGL Qt6::Network m)
# eglfs hands out its display device through a private header of Qt; without it (a desktop) there is no Screen Setup to act on
find_path(QPA_DIR qpa/qplatformnativeinterface.h HINTS ${Qt6Gui_INCLUDE_DIRS} PATH_SUFFIXES ${Qt6Gui_VERSION}/QtGui
	NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH)
if(QPA_DIR)
	set_source_files_properties(gamma.cpp PROPERTIES INCLUDE_DIRECTORIES "${QPA_DIR}" COMPILE_DEFINITIONS HAVE_QPA)
endif()
install(TARGETS scopegui RUNTIME DESTINATION bin)
