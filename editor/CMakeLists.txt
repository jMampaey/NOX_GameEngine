add_executable(editor)

target_sources(editor PRIVATE
    src/editor_stub.cpp
)

target_link_libraries(editor PRIVATE
    engine.interfaces
)