#include "gltf_parser.hpp"

#include "math.hpp"

#include <cgltf.h>

#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <memory>
#include <unordered_map>

// See gltf_parser.hpp for what is read and why nothing is converted.

namespace {

    struct CgltfDeleter {
        void operator()(cgltf_data* data) const { cgltf_free(data); }
    };
    using CgltfData = std::unique_ptr<cgltf_data, CgltfDeleter>;

    const char* ResultText(const cgltf_result result) {
        switch (result) {
            case cgltf_result_success:         return "success";
            case cgltf_result_data_too_short:  return "file is too short";
            case cgltf_result_unknown_format:  return "not a glTF or GLB file";
            case cgltf_result_invalid_json:    return "invalid JSON";
            case cgltf_result_invalid_gltf:    return "invalid glTF";
            case cgltf_result_invalid_options: return "invalid options";
            case cgltf_result_file_not_found:  return "file not found";
            case cgltf_result_io_error:        return "I/O error";
            case cgltf_result_out_of_memory:   return "out of memory";
            case cgltf_result_legacy_gltf:     return "glTF 1.0 is not supported";
            default:                           return "unknown error";
        }
    }

    void SetError(std::string* error, std::string text) {
        if (error) *error = std::move(text);
    }

    // Extensions without which the geometry can't be read at all. Anything
    // else that is "required" degrades to a warning where it is used.
    bool IsUnreadableRequiredExtension(const char* name) {
        return strcmp(name, "KHR_draco_mesh_compression") == 0 || strcmp(name, "EXT_meshopt_compression") == 0 ||
               strcmp(name, "KHR_meshopt_compression") == 0;
    }

    std::string Label(const char* name, const char* kind, const size_t index) {
        if (name && name[0]) return std::string(kind) + " '" + name + "'";
        return std::string(kind) + " #" + std::to_string(index);
    }

    // ── Images ─────────────────────────────────────────────────────────────

    bool DecodeDataUri(const char* uri, const cgltf_options& options, ImportedImage* out) {
        // data:<mime>;base64,<payload>
        const char* comma = strchr(uri, ',');
        const char* marker = strstr(uri, ";base64,");
        if (!comma || !marker || marker + 7 != comma) return false;

        out->mimeType.assign(uri + 5, marker); // after "data:"
        const char*  payload = comma + 1;
        const size_t length  = strlen(payload);
        if (length == 0 || length % 4 != 0) return false;
        size_t padding = 0;
        if (payload[length - 1] == '=') ++padding;
        if (payload[length - 2] == '=') ++padding;
        const size_t size = length / 4 * 3 - padding;

        void* decoded = nullptr;
        if (cgltf_load_buffer_base64(&options, size, payload, &decoded) != cgltf_result_success || !decoded) return false;
        const auto* bytes = static_cast<const uint8_t*>(decoded);
        out->bytes.assign(bytes, bytes + size);
        free(decoded); // cgltf's default allocator is malloc
        return true;
    }

    void ReadImages(const cgltf_data& data, const cgltf_options& options, ImportedScene* scene) {
        scene->images.resize(data.images_count);
        for (size_t i = 0; i < data.images_count; ++i) {
            const cgltf_image& image = data.images[i];
            ImportedImage&     out   = scene->images[i];
            if (image.name) out.name = image.name;
            if (image.mime_type) out.mimeType = image.mime_type;

            if (image.buffer_view) {
                const auto* bytes = static_cast<const uint8_t*>(cgltf_buffer_view_data(image.buffer_view));
                if (bytes) out.bytes.assign(bytes, bytes + image.buffer_view->size);
                else scene->warnings.push_back(Label(image.name, "image", i) + ": embedded data missing - skipped");
            } else if (image.uri && strncmp(image.uri, "data:", 5) == 0) {
                if (!DecodeDataUri(image.uri, options, &out))
                    scene->warnings.push_back(Label(image.name, "image", i) + ": unreadable data: URI - skipped");
            } else if (image.uri) {
                std::string uri = image.uri;
                cgltf_decode_uri(uri.data()); // "my%20file.png" -> "my file.png", in place
                uri.resize(strlen(uri.c_str()));
                out.uri = std::move(uri);
            } else {
                scene->warnings.push_back(Label(image.name, "image", i) + ": no data - skipped");
            }
        }
    }

    // ── Materials ──────────────────────────────────────────────────────────

    int32_t ImageIndex(const cgltf_data& data, const cgltf_texture_view& view, const std::string& material,
                       const char* slot, ImportedScene* scene) {
        if (!view.texture) return -1;
        if (!view.texture->image) {
            // e.g. KTX2 (KHR_texture_basisu) or WebP only: stb can't read those
            scene->warnings.push_back(material + ": " + slot + " texture has no PNG / JPEG image - slot left empty");
            return -1;
        }
        if (view.texcoord != 0)
            scene->warnings.push_back(material + ": " + slot + " texture uses TEXCOORD_" +
                                      std::to_string(view.texcoord) + " - only TEXCOORD_0 is imported");
        if (view.has_transform)
            scene->warnings.push_back(material + ": " + slot + " texture uses KHR_texture_transform - ignored");
        return static_cast<int32_t>(view.texture->image - data.images);
    }

    void ReadMaterials(const cgltf_data& data, ImportedScene* scene) {
        scene->materials.resize(data.materials_count);
        for (size_t i = 0; i < data.materials_count; ++i) {
            const cgltf_material& material = data.materials[i];
            ImportedMaterial&     out      = scene->materials[i];
            if (material.name) out.name = material.name;
            const std::string label = Label(material.name, "material", i);

            if (material.has_pbr_metallic_roughness) {
                const cgltf_pbr_metallic_roughness& pbr = material.pbr_metallic_roughness;
                out.baseColor = {pbr.base_color_factor[0], pbr.base_color_factor[1], pbr.base_color_factor[2],
                                 pbr.base_color_factor[3]};
                out.baseColorImage = ImageIndex(data, pbr.base_color_texture, label, "base colour", scene);
                out.metallic       = pbr.metallic_factor;
                out.roughness      = pbr.roughness_factor;
                out.metallicRoughnessImage =
                    ImageIndex(data, pbr.metallic_roughness_texture, label, "metallic-roughness", scene);
            } else if (material.has_pbr_specular_glossiness) {
                const cgltf_pbr_specular_glossiness& sg = material.pbr_specular_glossiness;
                out.baseColor      = {sg.diffuse_factor[0], sg.diffuse_factor[1], sg.diffuse_factor[2],
                                      sg.diffuse_factor[3]};
                out.baseColorImage = ImageIndex(data, sg.diffuse_texture, label, "diffuse", scene);
                out.metallic       = 0.f;
                out.roughness      = 1.f - sg.glossiness_factor;
                scene->warnings.push_back(label + ": specular-glossiness is not supported - imported as diffuse only");
            }

            out.normalImage       = ImageIndex(data, material.normal_texture, label, "normal", scene);
            out.normalScale       = material.normal_texture.scale;
            out.occlusionImage    = ImageIndex(data, material.occlusion_texture, label, "occlusion", scene);
            out.occlusionStrength = material.occlusion_texture.scale; // cgltf keeps "strength" in scale
            out.emissive          = {material.emissive_factor[0], material.emissive_factor[1], material.emissive_factor[2]};
            out.emissiveImage     = ImageIndex(data, material.emissive_texture, label, "emissive", scene);
            if (material.has_emissive_strength) out.emissiveStrength = material.emissive_strength.emissive_strength;

            switch (material.alpha_mode) {
                case cgltf_alpha_mode_mask:  out.alphaMode = ImportedAlphaMode::Mask; break;
                case cgltf_alpha_mode_blend: out.alphaMode = ImportedAlphaMode::Blend; break;
                default:                     out.alphaMode = ImportedAlphaMode::Opaque; break;
            }
            out.alphaCutoff = material.alpha_cutoff;
            out.doubleSided = material.double_sided != 0;

            if (material.unlit) scene->warnings.push_back(label + ": KHR_materials_unlit is not supported - imported as lit");
        }
    }

    // ── Primitives ─────────────────────────────────────────────────────────

    // Flat normals for a primitive without NORMAL (glTF spec: "client
    // implementations MUST calculate flat normals"). Every triangle gets its
    // own three vertices, so neighbours don't share (and smooth) a normal.
    void MakeFlatNormals(ImportedPrimitive* primitive) {
        std::vector<Vertex> flat;
        flat.reserve(primitive->indices.size());
        for (size_t t = 0; t + 2 < primitive->indices.size(); t += 3) {
            Vertex corners[3] = {primitive->vertices[primitive->indices[t]], primitive->vertices[primitive->indices[t + 1]],
                                 primitive->vertices[primitive->indices[t + 2]]};
            const vec3 p0 = {corners[0].position[0], corners[0].position[1], corners[0].position[2]};
            const vec3 p1 = {corners[1].position[0], corners[1].position[1], corners[1].position[2]};
            const vec3 p2 = {corners[2].position[0], corners[2].position[1], corners[2].position[2]};
            const vec3 n  = Math::Normalize(Math::Cross(p1 - p0, p2 - p0)); // CCW: points to the front
            for (Vertex& v : corners) {
                v.normal[0] = n.x;
                v.normal[1] = n.y;
                v.normal[2] = n.z;
                flat.push_back(v);
            }
        }
        primitive->vertices = std::move(flat);
        primitive->indices.resize(primitive->vertices.size());
        for (uint32_t i = 0; i < primitive->indices.size(); ++i) primitive->indices[i] = i;
    }

    // Returns false (with a warning) when the primitive is skipped
    bool ReadPrimitive(const cgltf_data& data, const cgltf_primitive& primitive, const std::string& label,
                       ImportedPrimitive* out, ImportedScene* scene) {
        if (primitive.type != cgltf_primitive_type_triangles) {
            scene->warnings.push_back(label + ": not a triangle list - skipped");
            return false;
        }

        const cgltf_accessor* position = nullptr;
        const cgltf_accessor* normal   = nullptr;
        const cgltf_accessor* tangent  = nullptr;
        const cgltf_accessor* uv       = nullptr;
        const cgltf_accessor* colour   = nullptr;
        for (size_t a = 0; a < primitive.attributes_count; ++a) {
            const cgltf_attribute& attribute = primitive.attributes[a];
            switch (attribute.type) {
                case cgltf_attribute_type_position: position = attribute.data; break;
                case cgltf_attribute_type_normal:   normal   = attribute.data; break;
                case cgltf_attribute_type_tangent:  tangent  = attribute.data; break;
                case cgltf_attribute_type_texcoord: if (attribute.index == 0) uv = attribute.data; break;
                case cgltf_attribute_type_color:    if (attribute.index == 0) colour = attribute.data; break;
                default: break; // joints / weights: Skeletal animation
            }
        }
        if (!position || position->count == 0) {
            scene->warnings.push_back(label + ": no POSITION - skipped");
            return false;
        }

        const size_t count = position->count;
        for (const cgltf_accessor* attribute : {normal, tangent, uv, colour}) {
            if (attribute && attribute->count != count) {
                scene->warnings.push_back(label + ": attribute counts differ - skipped");
                return false;
            }
        }
        if (primitive.targets_count > 0) scene->warnings.push_back(label + ": morph targets ignored");

        out->vertices.assign(count, Vertex{});
        for (size_t i = 0; i < count; ++i) {
            Vertex& v = out->vertices[i];
            cgltf_accessor_read_float(position, i, v.position, 3);
            if (normal) cgltf_accessor_read_float(normal, i, v.normal, 3);
            if (tangent) cgltf_accessor_read_float(tangent, i, v.tangent, 4);
            if (uv) cgltf_accessor_read_float(uv, i, v.uv, 2); // top-left origin already: no flip (D4)

            vec4 c = {1.f, 1.f, 1.f, 1.f};
            if (colour) {
                float rgba[4] = {1.f, 1.f, 1.f, 1.f};
                cgltf_accessor_read_float(colour, i, rgba, cgltf_num_components(colour->type));
                c = {rgba[0], rgba[1], rgba[2], rgba[3]};
            }
            v.colour = Math::PackRGBA(c);
        }

        if (primitive.indices) {
            out->indices.resize(primitive.indices->count);
            for (size_t i = 0; i < primitive.indices->count; ++i) {
                const size_t index = cgltf_accessor_read_index(primitive.indices, i);
                if (index >= count) {
                    scene->warnings.push_back(label + ": index out of range - skipped");
                    return false;
                }
                out->indices[i] = static_cast<uint32_t>(index);
            }
        } else {
            out->indices.resize(count);
            for (uint32_t i = 0; i < count; ++i) out->indices[i] = i;
        }
        if (out->indices.size() < 3 || out->indices.size() % 3 != 0) {
            scene->warnings.push_back(label + ": index count is not a multiple of 3 - skipped");
            return false;
        }

        out->material    = primitive.material ? static_cast<int32_t>(primitive.material - data.materials) : -1;
        out->hasTangents = tangent && normal;
        if (!normal) {
            MakeFlatNormals(out);
            if (tangent) scene->warnings.push_back(label + ": TANGENT without NORMAL - tangents regenerated");
            for (Vertex& v : out->vertices) v.tangent[0] = v.tangent[1] = v.tangent[2] = v.tangent[3] = 0.f;
        }
        return true;
    }

    // ── Meshes and nodes ───────────────────────────────────────────────────

    void ReadMeshes(const cgltf_data& data, ImportedScene* scene) {
        // Keys (D2): the name when it is set and unique in the file, else the index
        std::unordered_map<std::string, uint32_t> nameCount;
        for (size_t m = 0; m < data.meshes_count; ++m)
            if (data.meshes[m].name && data.meshes[m].name[0]) ++nameCount[data.meshes[m].name];

        scene->meshes.resize(data.meshes_count);
        for (size_t m = 0; m < data.meshes_count; ++m) {
            const cgltf_mesh& mesh = data.meshes[m];
            ImportedMesh&     out  = scene->meshes[m];
            if (mesh.name) out.name = mesh.name;
            out.key = !out.name.empty() && nameCount[out.name] == 1 ? "mesh:" + out.name : "mesh#" + std::to_string(m);

            const std::string label = Label(mesh.name, "mesh", m);
            for (size_t p = 0; p < mesh.primitives_count; ++p) {
                ImportedPrimitive primitive;
                if (ReadPrimitive(data, mesh.primitives[p], label + " primitive " + std::to_string(p), &primitive, scene))
                    out.primitives.push_back(std::move(primitive));
            }
            if (out.primitives.empty()) scene->warnings.push_back(label + ": no usable primitives");
        }
    }

    void VisitNode(const cgltf_data& data, const cgltf_node& node, std::vector<bool>& visited, ImportedScene* scene) {
        const size_t index = static_cast<size_t>(&node - data.nodes);
        if (visited[index]) return;
        visited[index] = true;

        if (node.mesh) {
            ImportedMesh& mesh = scene->meshes[static_cast<size_t>(node.mesh - data.meshes)];
            if (mesh.instanceCount++ == 0) {
                // cgltf gives a column-major matrix for column vectors. Read
                // row by row, the same 16 floats are its transpose: exactly the
                // engine's row-vector matrix.
                float world[16];
                cgltf_node_transform_world(&node, world);
                for (int r = 0; r < 4; ++r)
                    for (int c = 0; c < 4; ++c) mesh.transform.m[r][c] = world[r * 4 + c];
            }
        }
        for (size_t c = 0; c < node.children_count; ++c) VisitNode(data, *node.children[c], visited, scene);
    }

    void ReadNodes(const cgltf_data& data, ImportedScene* scene) {
        std::vector<bool> visited(data.nodes_count, false);
        const cgltf_scene* root = data.scene ? data.scene : (data.scenes_count > 0 ? &data.scenes[0] : nullptr);
        if (root)
            for (size_t n = 0; n < root->nodes_count; ++n) VisitNode(data, *root->nodes[n], visited, scene);
        // Nodes outside the default scene, in file order
        for (size_t n = 0; n < data.nodes_count; ++n)
            if (!data.nodes[n].parent) VisitNode(data, data.nodes[n], visited, scene);
    }

    bool Finish(cgltf_data* raw, const cgltf_options& options, const char* basePath, ImportedScene* out,
                std::string* error) {
        const CgltfData data(raw);

        for (size_t e = 0; e < data->extensions_required_count; ++e) {
            if (IsUnreadableRequiredExtension(data->extensions_required[e])) {
                SetError(error, std::string("requires ") + data->extensions_required[e] + ", which is not supported");
                return false;
            }
        }

        cgltf_result result = cgltf_load_buffers(&options, data.get(), basePath ? basePath : "");
        if (result != cgltf_result_success) {
            SetError(error, std::string("cannot load buffers: ") + ResultText(result));
            return false;
        }
        result = cgltf_validate(data.get());
        if (result != cgltf_result_success) {
            SetError(error, std::string("validation failed: ") + ResultText(result));
            return false;
        }

        ImportedScene scene;
        ReadImages(*data, options, &scene);
        ReadMaterials(*data, &scene);
        ReadMeshes(*data, &scene);
        ReadNodes(*data, &scene);
        scene.skinCount      = static_cast<uint32_t>(data->skins_count);
        scene.animationCount = static_cast<uint32_t>(data->animations_count);

        *out = std::move(scene);
        return true;
    }
}

bool ParseGltfFile(const char* path, ImportedScene* out, std::string* error) {
    if (!path || !out) {
        SetError(error, "null argument");
        return false;
    }
    const cgltf_options options{};
    cgltf_data*         data   = nullptr;
    const cgltf_result  result = cgltf_parse_file(&options, path, &data);
    if (result != cgltf_result_success) {
        SetError(error, ResultText(result));
        return false;
    }
    return Finish(data, options, path, out, error);
}

bool ParseGltfMemory(const void* bytes, const size_t size, const char* basePath, ImportedScene* out,
                     std::string* error) {
    if (!bytes || !out) {
        SetError(error, "null argument");
        return false;
    }
    const cgltf_options options{};
    cgltf_data*         data   = nullptr;
    const cgltf_result  result = cgltf_parse(&options, bytes, size, &data);
    if (result != cgltf_result_success) {
        SetError(error, ResultText(result));
        return false;
    }
    return Finish(data, options, basePath, out, error);
}