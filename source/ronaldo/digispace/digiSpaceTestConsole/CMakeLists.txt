add_executable(digiSpaceRender digiSpaceRender.cpp)
target_link_libraries(digiSpaceRender PRIVATE digiSpaceLib)
set_property(TARGET digiSpaceRender PROPERTY FOLDER "Ronaldo/digispace")
