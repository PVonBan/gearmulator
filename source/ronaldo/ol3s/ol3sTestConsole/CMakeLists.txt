add_executable(ol3sRender ol3sRender.cpp)
target_link_libraries(ol3sRender PRIVATE ol3sLib)
set_property(TARGET ol3sRender PROPERTY FOLDER "Ronaldo/ol3s")
