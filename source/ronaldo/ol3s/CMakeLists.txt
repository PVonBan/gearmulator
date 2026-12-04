cmake_minimum_required(VERSION 3.15)

add_subdirectory(ol3sLib)
add_subdirectory(ol3sTestConsole)

if(${CMAKE_PROJECT_NAME}_BUILD_JUCEPLUGIN)
	add_subdirectory(ol3sJucePlugin)
endif()
