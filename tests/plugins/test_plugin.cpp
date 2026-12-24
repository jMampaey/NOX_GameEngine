#include "i_editor_plugin.hpp"

// ── Test plugins ───────────────────────────────────────────────────────────
// Built several times by tests/CMakeLists.txt, each with one of these defined,
// for test_editor_plugins.cpp:
//
//   TEST_PLUGIN_GOOD           starts, presses Pause in Update and Stop in Stop
//   TEST_PLUGIN_REFUSES        Start returns false
//   TEST_PLUGIN_WRONG_VERSION  a newer API version; must never be created
//   TEST_PLUGIN_NO_VERSION     no version export; must never be created
//   TEST_PLUGIN_NO_FACTORY     a DLL that isn't a plugin

#if defined(TEST_PLUGIN_NO_FACTORY)

extern "C" __declspec(dllexport) int NotAPlugin() { return 1; }

#elif defined(TEST_PLUGIN_WRONG_VERSION) || defined(TEST_PLUGIN_NO_VERSION)

// Creating it would crash on purpose: the version has to be checked first
extern "C" __declspec(dllexport) IEditorPlugin* CreateEditorPlugin() { __debugbreak(); return nullptr; }
extern "C" __declspec(dllexport) void           DestroyEditorPlugin(IEditorPlugin*) {}
#if defined(TEST_PLUGIN_WRONG_VERSION)
extern "C" __declspec(dllexport) uint32_t GetEditorPluginApiVersion() { return NOX_EDITOR_PLUGIN_API_VERSION + 1; }
#endif

#else

namespace {

    class TestPlugin final : public IEditorPlugin {
    public:
        [[nodiscard]] const char* Name() const override { return "Test plugin"; }

        bool Start(const EditorPluginContext& context) override {
            m_context = context;
            if (!context.play || !context.log) return false;
#if defined(TEST_PLUGIN_REFUSES)
            return false;
#else
            context.play->Play();
            return true;
#endif
        }
        void Update() override { m_context.play->Pause(); }
        void Stop() override { m_context.play->Stop(); }

    private:
        EditorPluginContext m_context;
    };

} // namespace

NOX_EDITOR_PLUGIN(TestPlugin)

#endif