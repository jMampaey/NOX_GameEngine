#include <doctest/doctest.h>
#include "render_system.hpp"
#include "scene_manager.hpp"
#include "material_registry.hpp"
#include "mesh_registry.hpp"
#include "texture_registry.hpp"
#include "nox_mat.hpp"
#include "math.hpp"

#include "support/cooked_files.hpp"
#include "support/stub_renderer.hpp"

#include <cstdio>

// ── Material binding (PBR step 3b) ─────────────────────────────────────────
// MaterialRegistry::Resolve fills every slot and factor of the renderer's
// Material, missing textures stay INVALID_TEXTURE (the renderer's defaults),
// and RenderSystem hands it to DrawMesh with nox.Material's tintOverride
// applied to the base colour only.

namespace {

    // Writes bytes to a file; false if it can't be opened or written
    bool WriteFile(const char* path, const void* data, const size_t size) {
        FILE* f = nullptr;
        if (fopen_s(&f, path, "wb") != 0 || !f) return false;
        const bool ok = fwrite(data, 1, size, f) == size;
        fclose(f);
        return ok;
    }

    struct World {
        TestFiles::ScratchDir dir{"material_binding"};
        SceneManager          scene;
        MaterialRegistry      materials;
        MeshRegistry          meshes;
        TextureRegistry       textures;
        RecordingRenderer     renderer;

        World() {
            meshes.Init(dir.root.c_str());
            textures.Init(dir.root.c_str());
            materials.Init(dir.root.c_str());
        }
        ~World() {
            materials.Shutdown();
            textures.Shutdown(&renderer);
            meshes.Shutdown(&renderer);
        }

        AssetID LoadedTexture() {
            const AssetID id = AssetID::Generate();
            REQUIRE(TestFiles::WriteCookedTexture(dir.root, id));
            REQUIRE(textures.Load(id, &renderer) != INVALID_TEXTURE);
            return id;
        }

        AssetID LoadedMaterial(const MaterialData& data) {
            const AssetID id = AssetID::Generate();
            char          path[512];
            REQUIRE(MakeCookedPath(path, sizeof(path), dir.root.c_str(), id, AssetType::Material));
            NoxMatFile file{};
            file.magic   = NOX_MAT_MAGIC;
            file.version = NOX_MAT_VERSION;
            file.id      = id;
            MaterialToCooked(data, file);
            REQUIRE(WriteFile(path, &file, sizeof(file)));
            REQUIRE(materials.Load(id));
            return id;
        }

        AssetID LoadedMesh() {
            const AssetID id = AssetID::Generate();
            REQUIRE(TestFiles::WriteCookedMesh(dir.root, id));
            REQUIRE(meshes.Load(id, &renderer) != INVALID_MESH);
            return id;
        }
    };

    // Every factor away from its default
    MaterialData Factors() {
        MaterialData m;
        m.tint              = 0xFF204060;
        m.metallic          = 1.f;
        m.roughness         = 0.2f;
        m.normalStrength    = 0.5f;
        m.occlusionStrength = 0.75f;
        m.emissive          = 0xFF0000FF;
        m.emissiveIntensity = 3.f;
        m.alphaMode         = MaterialAlphaMode::Mask;
        m.alphaCutoff       = 0.4f;
        return m;
    }

} // namespace

TEST_SUITE("Material binding") {

    TEST_CASE("Resolve gives every factor") {
        World         w;
        const AssetID id = w.LoadedMaterial(Factors());

        const Material m = w.materials.Resolve(id, &w.textures);
        CHECK(m.tint == 0xFF204060u);
        CHECK(m.metallic == 1.f);
        CHECK(m.roughness == 0.2f);
        CHECK(m.normalStrength == 0.5f);
        CHECK(m.occlusionStrength == 0.75f);
        CHECK(m.emissive == 0xFF0000FFu);
        CHECK(m.emissiveIntensity == 3.f);
        CHECK(m.alphaMode == MaterialAlphaMode::Mask);
        CHECK(m.alphaCutoff == 0.4f);
    }

    TEST_CASE("Resolve gives each loaded texture's handle in its own slot") {
        World         w;
        const AssetID base   = w.LoadedTexture();
        const AssetID orm    = w.LoadedTexture();
        const AssetID normal = w.LoadedTexture();
        const AssetID ao     = w.LoadedTexture();
        const AssetID glow   = w.LoadedTexture();

        MaterialData data;
        data.texture                  = base;
        data.metallicRoughnessTexture = orm;
        data.normalTexture            = normal;
        data.occlusionTexture         = ao;
        data.emissiveTexture          = glow;
        const AssetID id = w.LoadedMaterial(data);

        const Material m = w.materials.Resolve(id, &w.textures);
        CHECK(m.texture == w.textures.Get(base));
        CHECK(m.metallicRoughnessTexture == w.textures.Get(orm));
        CHECK(m.normalTexture == w.textures.Get(normal));
        CHECK(m.occlusionTexture == w.textures.Get(ao));
        CHECK(m.emissiveTexture == w.textures.Get(glow));

        // Five different textures, five different handles
        const TextureHandle handles[] = {m.texture, m.metallicRoughnessTexture, m.normalTexture,
                                         m.occlusionTexture, m.emissiveTexture};
        for (int i = 0; i < 5; ++i)
            for (int j = i + 1; j < 5; ++j) CHECK(handles[i] != handles[j]);
    }

    TEST_CASE("Empty and unloaded texture slots resolve to INVALID_TEXTURE") {
        World         w;
        const AssetID loaded = w.LoadedTexture();

        MaterialData data;
        data.texture       = loaded;
        data.normalTexture = AssetID::Generate(); // set, but never loaded
        const AssetID id   = w.LoadedMaterial(data);

        const Material m = w.materials.Resolve(id, &w.textures);
        CHECK(m.texture == w.textures.Get(loaded));
        CHECK(m.normalTexture == INVALID_TEXTURE);            // the renderer's flat default
        CHECK(m.metallicRoughnessTexture == INVALID_TEXTURE); // empty: white
        CHECK(m.occlusionTexture == INVALID_TEXTURE);
        CHECK(m.emissiveTexture == INVALID_TEXTURE);

        // Without a texture registry nothing resolves, the factors still do
        const Material noTextures = w.materials.Resolve(id, nullptr);
        CHECK(noTextures.texture == INVALID_TEXTURE);
    }

    TEST_CASE("An unknown material resolves to the default Material") {
        World          w;
        const Material m = w.materials.Resolve(AssetID::Generate(), &w.textures);
        const Material defaults;
        CHECK(m.texture == INVALID_TEXTURE);
        CHECK(m.tint == defaults.tint);
        CHECK(m.metallic == defaults.metallic);
        CHECK(m.roughness == defaults.roughness);
        CHECK(m.alphaMode == MaterialAlphaMode::Opaque);
    }

    TEST_CASE("RenderSystem draws with every factor and applies tintOverride to the base colour only") {
        World          w;
        const AssetID  material = w.LoadedMaterial(Factors());
        const EntityID entity   = w.scene.CreateEntity("Sphere");
        w.scene.SetMesh(entity, w.LoadedMesh());
        w.scene.SetMaterial(entity, material, 0x80FFFFFF); // half alpha on top

        w.renderer.draws.clear();
        RenderSystem::Draw(&w.scene, &w.meshes, &w.materials, &w.textures, &w.renderer);
        REQUIRE(w.renderer.draws.size() == 1);

        const Material& drawn = w.renderer.draws[0].material;
        CHECK(drawn.tint == Math::CombineTint(0xFF204060u, 0x80FFFFFFu));
        CHECK(drawn.emissive == 0xFF0000FFu); // not tinted
        CHECK(drawn.metallic == 1.f);
        CHECK(drawn.roughness == 0.2f);
        CHECK(drawn.alphaMode == MaterialAlphaMode::Mask);
        CHECK(drawn.alphaCutoff == 0.4f);
    }

    TEST_CASE("Material keeps texture and tint first for older brace lists") {
        const Material m{7u, 0xFF112233u};
        CHECK(m.texture == 7u);
        CHECK(m.tint == 0xFF112233u);
        CHECK(m.metallicRoughnessTexture == INVALID_TEXTURE);
    }
}
