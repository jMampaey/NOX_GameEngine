#include <doctest/doctest.h>
#include "component_registry.hpp"

#include <cstring>

// ── Component icons (roadmap: Editor icons, step 4) ────────────────────────
// r.Icon("name") in NOX_META stores an icon name on the ComponentInfo; the
// registry hands it to the editor unchanged. Which names the editor knows is
// tested on the editor side (test_editor_icons.cpp).
//
// Only valid components are declared here: engine.tests' RegisterAllComponents
// test expects exactly two broken ones (test_reflection.cpp). The malformed
// name case uses the builder directly instead.

namespace icon_test {

    struct TestIconed {
        float brightness = 1.f;
    };
    NOX_COMPONENT(TestIconed, "test.Iconed", brightness)
    NOX_META(TestIconed) {
        r.Icon("lightbulb");
        r.Meta(&TestIconed::brightness).Range(0.f, 10.f);
    }

    struct TestNoIcon {
        float value = 0.f;
    };
    NOX_COMPONENT(TestNoIcon, "test.NoIcon", value)

    struct TestIconedTag {
        bool enabled = true;
    };
    NOX_TAG_COMPONENT(TestIconedTag, "test.IconedTag")
    NOX_META(TestIconedTag) {
        r.Icon("move-3d");
    }

} // namespace icon_test

using namespace icon_test;

TEST_SUITE("ComponentIcons") {

    TEST_CASE("Icon() stores the name and leaves the rest of the metadata alone") {
        ValidationError error;
        const ComponentInfo* info = BuildComponentInfo<TestIconed>(error);
        REQUIRE(info != nullptr);
        CHECK_FALSE(error.HasError());
        REQUIRE(info->icon != nullptr);
        CHECK(std::strcmp(info->icon, "lightbulb") == 0);
        CHECK(FindField(*info, "brightness")->hasRange);
    }

    TEST_CASE("A component without Icon() has no icon") {
        ValidationError error;
        const ComponentInfo* info = BuildComponentInfo<TestNoIcon>(error);
        REQUIRE(info != nullptr);
        CHECK(info->icon == nullptr);
    }

    TEST_CASE("A tag component can have an icon") {
        ValidationError error;
        const ComponentInfo* info = BuildComponentInfo<TestIconedTag>(error);
        REQUIRE(info != nullptr);
        CHECK(info->fieldCount == 0);
        REQUIRE(info->icon != nullptr);
        CHECK(std::strcmp(info->icon, "move-3d") == 0);
    }

    TEST_CASE("Rebuilding keeps the icon") {
        ValidationError error;
        BuildComponentInfo<TestIconed>(error);
        const ComponentInfo* again = BuildComponentInfo<TestIconed>(error);
        REQUIRE(again != nullptr);
        REQUIRE(again->icon != nullptr);
        CHECK(std::strcmp(again->icon, "lightbulb") == 0);
    }

    TEST_CASE("The icon survives registration and lookup") {
        ComponentRegistry registry;
        RegisterAllComponents(registry, ComponentOwner::Game);
        const ComponentInfo* iconed = registry.Find("test.Iconed");
        REQUIRE(iconed != nullptr);
        REQUIRE(iconed->icon != nullptr);
        CHECK(std::strcmp(iconed->icon, "lightbulb") == 0);
        REQUIRE(registry.Find("test.NoIcon") != nullptr);
        CHECK(registry.Find("test.NoIcon")->icon == nullptr);
    }

    TEST_CASE("IsValidIconName accepts Lucide-style names only") {
        CHECK(IsValidIconName("lightbulb"));
        CHECK(IsValidIconName("move-3d"));
        CHECK(IsValidIconName("trash-2"));
        CHECK(IsValidIconName("x"));

        CHECK_FALSE(IsValidIconName(nullptr));
        CHECK_FALSE(IsValidIconName(""));
        CHECK_FALSE(IsValidIconName("Lightbulb"));
        CHECK_FALSE(IsValidIconName("light bulb"));
        CHECK_FALSE(IsValidIconName("light_bulb"));
        CHECK_FALSE(IsValidIconName("icons/lightbulb"));

        char longest[kMaxComponentIconName + 1];
        std::memset(longest, 'a', kMaxComponentIconName);
        longest[kMaxComponentIconName] = '\0';
        CHECK(IsValidIconName(longest));

        char tooLong[kMaxComponentIconName + 2];
        std::memset(tooLong, 'a', kMaxComponentIconName + 1);
        tooLong[kMaxComponentIconName + 1] = '\0';
        CHECK_FALSE(IsValidIconName(tooLong));
    }

    TEST_CASE("A malformed icon name is a build error and sets no icon") {
        ComponentInfo   info;
        ValidationError error;
        ComponentMetaBuilder<TestNoIcon> builder(nullptr, 0, &info, &error);
        builder.Icon("Not An Icon");
        CHECK(error.HasError());
        CHECK(std::strstr(error.message, "Icon()") != nullptr);
        CHECK(info.icon == nullptr);

        ComponentInfo   info2;
        ValidationError error2;
        ComponentMetaBuilder<TestNoIcon> builder2(nullptr, 0, &info2, &error2);
        builder2.Icon(nullptr);
        CHECK(error2.HasError());
        CHECK(info2.icon == nullptr);
    }
}