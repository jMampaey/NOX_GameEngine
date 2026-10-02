#include "component_extensions.hpp"

#include <cstring>
#include <vector>

// The table of editor extensions, one entry per component that needs one.
// Filled as the engine components move to reflection (Phase 17, Step 5b).

namespace {

    const std::vector<ComponentExtension> kExtensions = {};

} // namespace

const ComponentExtension* FindComponentExtension(const char* componentName) {
    if (!componentName) return nullptr;
    for (const ComponentExtension& extension : kExtensions) {
        if (std::strcmp(extension.component, componentName) == 0) return &extension;
    }
    return nullptr;
}