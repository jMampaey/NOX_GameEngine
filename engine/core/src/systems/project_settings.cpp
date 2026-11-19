#include "project_settings.hpp"

#include <filesystem>
#include <utility>

namespace ProjectSettings {

    std::string StartupScenePath(const SettingsRegistry& settings, const std::string& contentRoot) {
        const std::string relative = settings.Get<ProjectGeneralSettings>().startupScene;
        if (relative.empty()) return {};
        return (std::filesystem::path(contentRoot) / relative).lexically_normal().generic_string();
    }

    uint32_t ApplyInputBindings(const SettingsRegistry& settings, IInput* input, std::vector<std::string>* warnings) {
        InputBindings::Set set;
        InputBindings::Parse(settings.Get<ProjectInputSettings>().bindings, &set, warnings);
        return InputBindings::Apply(set, input);
    }

    namespace {
        using PairField = bool ProjectCollisionSettings::*;

        // kPairs[a][b] for a <= b, in CollisionLayer order
        constexpr PairField kPairs[COLLISION_LAYER_COUNT][COLLISION_LAYER_COUNT] = {
            {&ProjectCollisionSettings::worldWorld, &ProjectCollisionSettings::worldDynamic,
             &ProjectCollisionSettings::worldCharacter, &ProjectCollisionSettings::worldEnemy,
             &ProjectCollisionSettings::worldTrigger},
            {nullptr, &ProjectCollisionSettings::dynamicDynamic, &ProjectCollisionSettings::dynamicCharacter,
             &ProjectCollisionSettings::dynamicEnemy, &ProjectCollisionSettings::dynamicTrigger},
            {nullptr, nullptr, &ProjectCollisionSettings::characterCharacter,
             &ProjectCollisionSettings::characterEnemy, &ProjectCollisionSettings::characterTrigger},
            {nullptr, nullptr, nullptr, &ProjectCollisionSettings::enemyEnemy,
             &ProjectCollisionSettings::enemyTrigger},
            {nullptr, nullptr, nullptr, nullptr, &ProjectCollisionSettings::triggerTrigger},
        };
        static_assert(COLLISION_LAYER_COUNT == 5, "add the new layer's pairs to ProjectCollisionSettings and kPairs");

        PairField FieldOf(const CollisionLayer a, const CollisionLayer b) {
            auto ia = static_cast<uint32_t>(a), ib = static_cast<uint32_t>(b);
            if (ia >= COLLISION_LAYER_COUNT || ib >= COLLISION_LAYER_COUNT) return nullptr;
            if (ia > ib) std::swap(ia, ib);
            return kPairs[ia][ib];
        }
    } // namespace

    bool* CollisionPair(ProjectCollisionSettings& collision, const CollisionLayer a, const CollisionLayer b) {
        const PairField field = FieldOf(a, b);
        return field ? &(collision.*field) : nullptr;
    }

    const bool* CollisionPair(const ProjectCollisionSettings& collision, const CollisionLayer a,
                              const CollisionLayer b) {
        const PairField field = FieldOf(a, b);
        return field ? &(collision.*field) : nullptr;
    }

    CollisionMatrix CollisionMatrixFrom(const ProjectCollisionSettings& collision) {
        CollisionMatrix matrix;
        for (uint32_t a = 0; a < COLLISION_LAYER_COUNT; ++a)
            for (uint32_t b = a; b < COLLISION_LAYER_COUNT; ++b) {
                const auto la = static_cast<CollisionLayer>(a), lb = static_cast<CollisionLayer>(b);
                matrix.Set(la, lb, *CollisionPair(collision, la, lb));
            }
        return matrix;
    }

} // namespace ProjectSettings