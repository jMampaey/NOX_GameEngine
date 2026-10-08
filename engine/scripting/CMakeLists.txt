# engine/scripting

add_library(engine.scripting SHARED)

target_sources(engine.scripting PRIVATE
        src/scripting_module.cpp
        src/scripting_module.hpp
)

# engine.core.objects: ComponentRegistry::UnregisterAllOwnedBy, called when
# game.dll is unloaded (Phase 17, Step 2)
target_link_libraries(engine.scripting
        PUBLIC  engine.interfaces
        PRIVATE engine.core.objects
)