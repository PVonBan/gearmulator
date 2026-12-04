add_subdirectory(digiSpaceLib)
add_subdirectory(digiSpaceTestConsole)

if(${CMAKE_PROJECT_NAME}_BUILD_JUCEPLUGIN)
	add_subdirectory(digiSpaceJucePlugin)
endif()
