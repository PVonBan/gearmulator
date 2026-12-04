add_executable(candyVerbRender candyVerbRender.cpp)
target_link_libraries(candyVerbRender PRIVATE candyVerbLib)
set_property(TARGET candyVerbRender PROPERTY FOLDER "Ronaldo/candyverb")
