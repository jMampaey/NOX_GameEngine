#include "gltf_parser.hpp"

#include "math.hpp"

#include <cgltf.h>

#include <algorithm>
#include <cmath>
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

    // Keys (D2): "<prefix>:<name>" when the name is set and unique among
    // `names`, else "<prefix>#<index>"
    std::vector<std::string> MakeKeys(const std::vector<std::string>& names, const char* prefix) {
        std::unordered_map<std::string, uint32_t> count;
        for (const std::string& name : names)
            if (!name.empty()) ++count[name];
        std::vector<std::string> keys(names.size());
        for (size_t i = 0; i < names.size(); ++i)
            keys[i] = !names[i].empty() && count[names[i]] == 1 ? std::string(prefix) + ":" + names[i]
                                                                 : std::string(prefix) + "#" + std::to_string(i);
        return keys;
    }

    // cgltf gives column-major matrices for column vectors. Read row by row,
    // the same 16 floats are the transpose: exactly the engine's row-vector
    // matrix.
    mat4 RowVectorMatrix(const float columnMajor[16]) {
        mat4 m{};
        for (int r = 0; r < 4; ++r)
            for (int c = 0; c < 4; ++c) m.m[r][c] = columnMajor[r * 4 + c];
        return m;
    }

    mat4 NodeWorld(const cgltf_node* node) {
        if (!node) return Math::Identity();
        float world[16];
        cgltf_node_transform_world(node, world);
        return RowVectorMatrix(world);
    }

    // Unit quaternion (x, y, z, w) of a rotation matrix for column vectors
    vec4 QuatFromRotation(const float R[3][3]) {
        const float trace = R[0][0] + R[1][1] + R[2][2];
        vec4        q;
        if (trace > 0.f) {
            const float s = std::sqrt(trace + 1.f) * 2.f;
            q = {(R[2][1] - R[1][2]) / s, (R[0][2] - R[2][0]) / s, (R[1][0] - R[0][1]) / s, 0.25f * s};
        } else if (R[0][0] > R[1][1] && R[0][0] > R[2][2]) {
            const float s = std::sqrt(1.f + R[0][0] - R[1][1] - R[2][2]) * 2.f;
            q = {0.25f * s, (R[0][1] + R[1][0]) / s, (R[0][2] + R[2][0]) / s, (R[2][1] - R[1][2]) / s};
        } else if (R[1][1] > R[2][2]) {
            const float s = std::sqrt(1.f + R[1][1] - R[0][0] - R[2][2]) * 2.f;
            q = {(R[0][1] + R[1][0]) / s, 0.25f * s, (R[1][2] + R[2][1]) / s, (R[0][2] - R[2][0]) / s};
        } else {
            const float s = std::sqrt(1.f + R[2][2] - R[0][0] - R[1][1]) * 2.f;
            q = {(R[0][2] + R[2][0]) / s, (R[1][2] + R[2][1]) / s, 0.25f * s, (R[1][0] - R[0][1]) / s};
        }
        const vec4 n = Math::Normalize(q);
        return Math::LengthSquared(n) > 0.f ? n : vec4{0.f, 0.f, 0.f, 1.f};
    }

    // A node's local transform as translation / rotation / scale. Exact for
    // TRS nodes; a "matrix" node is decomposed (shear, which TRS can't hold,
    // is lost — glTF forbids it on animated nodes anyway).
    void NodeLocalTRS(const cgltf_node& node, vec3* t, vec4* r, vec3* s) {
        if (!node.has_matrix) {
            *t = node.has_translation ? vec3{node.translation[0], node.translation[1], node.translation[2]} : vec3{};
            *r = node.has_rotation ? Math::Normalize(vec4{node.rotation[0], node.rotation[1], node.rotation[2],
                                                          node.rotation[3]})
                                   : vec4{0.f, 0.f, 0.f, 1.f};
            if (Math::LengthSquared(*r) == 0.f) *r = {0.f, 0.f, 0.f, 1.f};
            *s = node.has_scale ? vec3{node.scale[0], node.scale[1], node.scale[2]} : vec3{1.f, 1.f, 1.f};
            return;
        }
        const float* m = node.matrix; // column-major: element (row, col) is m[col * 4 + row]
        *t = {m[12], m[13], m[14]};
        float scale[3];
        for (int c = 0; c < 3; ++c)
            scale[c] = std::sqrt(m[c * 4 + 0] * m[c * 4 + 0] + m[c * 4 + 1] * m[c * 4 + 1] + m[c * 4 + 2] * m[c * 4 + 2]);
        // A mirrored matrix: put the flip in the X scale, keep a proper rotation
        const float det = m[0] * (m[5] * m[10] - m[9] * m[6]) - m[4] * (m[1] * m[10] - m[9] * m[2]) +
                          m[8] * (m[1] * m[6] - m[5] * m[2]);
        if (det < 0.f) scale[0] = -scale[0];
        float R[3][3];
        for (int row = 0; row < 3; ++row)
            for (int c = 0; c < 3; ++c) R[row][c] = scale[c] != 0.f ? m[c * 4 + row] / scale[c] : (row == c ? 1.f : 0.f);
        *r = QuatFromRotation(R);
        *s = {scale[0], scale[1], scale[2]};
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
    // Skin weights, when present, are un-welded the same way.
    void MakeFlatNormals(ImportedPrimitive* primitive) {
        const bool                       skinned = !primitive->skin.empty();
        std::vector<Vertex>              flat;
        std::vector<ImportedSkinWeights> flatSkin;
        flat.reserve(primitive->indices.size());
        if (skinned) flatSkin.reserve(primitive->indices.size());
        for (size_t t = 0; t + 2 < primitive->indices.size(); t += 3) {
            const uint32_t ids[3]     = {primitive->indices[t], primitive->indices[t + 1], primitive->indices[t + 2]};
            Vertex         corners[3] = {primitive->vertices[ids[0]], primitive->vertices[ids[1]],
                                         primitive->vertices[ids[2]]};
            const vec3 p0 = {corners[0].position[0], corners[0].position[1], corners[0].position[2]};
            const vec3 p1 = {corners[1].position[0], corners[1].position[1], corners[1].position[2]};
            const vec3 p2 = {corners[2].position[0], corners[2].position[1], corners[2].position[2]};
            const vec3 n  = Math::Normalize(Math::Cross(p1 - p0, p2 - p0)); // CCW: points to the front
            for (int k = 0; k < 3; ++k) {
                corners[k].normal[0] = n.x;
                corners[k].normal[1] = n.y;
                corners[k].normal[2] = n.z;
                flat.push_back(corners[k]);
                if (skinned) flatSkin.push_back(primitive->skin[ids[k]]);
            }
        }
        primitive->vertices = std::move(flat);
        primitive->skin     = std::move(flatSkin);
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
        const cgltf_accessor* joints   = nullptr;
        const cgltf_accessor* weights  = nullptr;
        bool                  moreInfluences = false;
        for (size_t a = 0; a < primitive.attributes_count; ++a) {
            const cgltf_attribute& attribute = primitive.attributes[a];
            switch (attribute.type) {
                case cgltf_attribute_type_position: position = attribute.data; break;
                case cgltf_attribute_type_normal:   normal   = attribute.data; break;
                case cgltf_attribute_type_tangent:  tangent  = attribute.data; break;
                case cgltf_attribute_type_texcoord: if (attribute.index == 0) uv = attribute.data; break;
                case cgltf_attribute_type_color:    if (attribute.index == 0) colour = attribute.data; break;
                case cgltf_attribute_type_joints:
                    if (attribute.index == 0) joints = attribute.data;
                    else moreInfluences = true;
                    break;
                case cgltf_attribute_type_weights:
                    if (attribute.index == 0) weights = attribute.data;
                    else moreInfluences = true;
                    break;
                default: break;
            }
        }
        if (!position || position->count == 0) {
            scene->warnings.push_back(label + ": no POSITION - skipped");
            return false;
        }

        const size_t count = position->count;
        for (const cgltf_accessor* attribute : {normal, tangent, uv, colour, joints, weights}) {
            if (attribute && attribute->count != count) {
                scene->warnings.push_back(label + ": attribute counts differ - skipped");
                return false;
            }
        }
        if (primitive.targets_count > 0) scene->warnings.push_back(label + ": morph targets ignored");
        if ((joints == nullptr) != (weights == nullptr))
            scene->warnings.push_back(label + ": JOINTS_0 without WEIGHTS_0 (or the reverse) - skin weights ignored");
        if (moreInfluences && joints && weights)
            scene->warnings.push_back(label + ": more than 4 joint influences - only JOINTS_0 / WEIGHTS_0 are imported");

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

        // Raw skin data, in the file's joint order; remapped and normalised
        // once the mesh's skin is known (FinishSkinnedMeshes)
        if (joints && weights) {
            out->skin.assign(count, ImportedSkinWeights{});
            for (size_t i = 0; i < count; ++i) {
                ImportedSkinWeights& s = out->skin[i];
                cgltf_uint           j[4] = {0, 0, 0, 0};
                cgltf_accessor_read_uint(joints, i, j, 4);
                cgltf_accessor_read_float(weights, i, s.weights, 4);
                for (int k = 0; k < 4; ++k) s.joints[k] = static_cast<uint16_t>(std::min<cgltf_uint>(j[k], UINT16_MAX));
            }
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
        std::vector<std::string> names(data.meshes_count);
        for (size_t m = 0; m < data.meshes_count; ++m)
            if (data.meshes[m].name) names[m] = data.meshes[m].name;
        const std::vector<std::string> keys = MakeKeys(names, "mesh");

        scene->meshes.resize(data.meshes_count);
        for (size_t m = 0; m < data.meshes_count; ++m) {
            const cgltf_mesh& mesh = data.meshes[m];
            ImportedMesh&     out  = scene->meshes[m];
            out.name = names[m];
            out.key  = keys[m];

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
                if (node.skin) {
                    // glTF: a skinned mesh's node transform is ignored; the
                    // joints place it. Its vertices are baked as they are.
                    mesh.skin      = static_cast<int32_t>(node.skin - data.skins);
                    mesh.transform = Math::Identity();
                } else {
                    mesh.transform = NodeWorld(&node);
                }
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

    // ── Skins ──────────────────────────────────────────────────────────────

    // Reads every skin with its joints in parents-first order. `remaps[s]`
    // maps the file's joint index of skin s to the new one; it is empty for
    // a skin that was skipped (whose meshes are then imported static).
    void ReadSkins(const cgltf_data& data, ImportedScene* scene, std::vector<std::vector<uint32_t>>* remaps) {
        std::vector<std::string> names(data.skins_count);
        for (size_t s = 0; s < data.skins_count; ++s)
            if (data.skins[s].name) names[s] = data.skins[s].name;
        const std::vector<std::string> keys = MakeKeys(names, "skeleton");

        scene->skins.resize(data.skins_count);
        remaps->assign(data.skins_count, {});
        for (size_t s = 0; s < data.skins_count; ++s) {
            const cgltf_skin& skin  = data.skins[s];
            ImportedSkin&     out   = scene->skins[s];
            const std::string label = Label(skin.name, "skin", s);
            out.name = names[s];
            out.key  = keys[s];

            const size_t count = skin.joints_count;
            if (count == 0) {
                scene->warnings.push_back(label + ": has no joints - skipped");
                continue;
            }

            // The file's index of every joint node; a node listed twice is broken
            std::unordered_map<const cgltf_node*, uint32_t> fileIndex;
            bool duplicate = false;
            for (size_t j = 0; j < count; ++j)
                duplicate = !fileIndex.emplace(skin.joints[j], static_cast<uint32_t>(j)).second || duplicate;
            if (duplicate) {
                scene->warnings.push_back(label + ": lists a joint twice - skipped");
                continue;
            }

            // Parent: the nearest ancestor that is a joint of this skin
            std::vector<int32_t> fileParent(count, -1);
            for (size_t j = 0; j < count; ++j) {
                const cgltf_node* p = skin.joints[j]->parent;
                while (p && fileIndex.find(p) == fileIndex.end()) p = p->parent;
                if (p) fileParent[j] = static_cast<int32_t>(fileIndex.at(p));
            }

            // Parents first: place every joint after its parent (depth-first)
            std::vector<uint32_t>& remap = (*remaps)[s];
            remap.assign(count, UINT32_MAX);
            std::vector<uint32_t> order;
            order.reserve(count);
            for (size_t j = 0; j < count; ++j) {
                // Walk up to the first placed ancestor, then place downwards
                std::vector<uint32_t> chain;
                for (int32_t k = static_cast<int32_t>(j); k >= 0 && remap[static_cast<size_t>(k)] == UINT32_MAX;
                     k = fileParent[static_cast<size_t>(k)])
                    chain.push_back(static_cast<uint32_t>(k));
                for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
                    remap[*it] = static_cast<uint32_t>(order.size());
                    order.push_back(*it);
                }
            }

            mat4 rootParentWorld = Math::Identity();
            bool rootFound = false, rootsDisagree = false;
            out.joints.resize(count);
            for (size_t n = 0; n < count; ++n) {
                const uint32_t    j    = order[n];
                const cgltf_node* node = skin.joints[j];
                ImportedJoint&    joint = out.joints[n];
                if (node->name) joint.name = node->name;
                joint.node   = static_cast<uint32_t>(node - data.nodes);
                joint.parent = fileParent[j] >= 0 ? static_cast<int32_t>(remap[static_cast<size_t>(fileParent[j])]) : -1;
                NodeLocalTRS(*node, &joint.translation, &joint.rotation, &joint.scale);

                if (skin.inverse_bind_matrices) {
                    float ibm[16];
                    if (cgltf_accessor_read_float(skin.inverse_bind_matrices, j, ibm, 16))
                        joint.inverseBind = RowVectorMatrix(ibm);
                }

                if (joint.parent < 0) {
                    const mat4 parentWorld = NodeWorld(node->parent);
                    if (!rootFound) rootParentWorld = parentWorld;
                    else if (parentWorld != rootParentWorld) rootsDisagree = true;
                    rootFound = true;
                }
            }
            out.rootTransform = rootParentWorld;

            if (skin.inverse_bind_matrices && skin.inverse_bind_matrices->count < count)
                scene->warnings.push_back(label + ": fewer inverse bind matrices than joints - the rest are identity");
            if (rootsDisagree)
                scene->warnings.push_back(label + ": root joints have different parent transforms - the first one's is used");
        }
    }

    // Once every mesh knows its skin: joint indices into the reordered list,
    // weights normalised, and skin data where it doesn't belong dropped
    void FinishSkinnedMeshes(const std::vector<std::vector<uint32_t>>& remaps, ImportedScene* scene) {
        for (size_t m = 0; m < scene->meshes.size(); ++m) {
            ImportedMesh&     mesh  = scene->meshes[m];
            const std::string label = mesh.name.empty() ? "mesh #" + std::to_string(m) : "mesh '" + mesh.name + "'";

            if (mesh.skin >= 0 && remaps[static_cast<size_t>(mesh.skin)].empty()) {
                scene->warnings.push_back(label + ": its skin was skipped - imported as a static mesh");
                mesh.skin = -1;
            }
            if (mesh.skin < 0) {
                bool hadWeights = false;
                for (ImportedPrimitive& p : mesh.primitives) {
                    hadWeights = hadWeights || !p.skin.empty();
                    p.skin.clear();
                }
                if (hadWeights && mesh.instanceCount > 0)
                    scene->warnings.push_back(label + ": has joint weights but no skinned node uses it - weights ignored");
                continue;
            }

            const std::vector<uint32_t>& remap = remaps[static_cast<size_t>(mesh.skin)];
            bool missing = false, outOfRange = false, zeroWeights = false;
            for (ImportedPrimitive& p : mesh.primitives) {
                if (p.skin.empty()) {
                    // Rigidly attached to the first (root) joint
                    p.skin.assign(p.vertices.size(), ImportedSkinWeights{});
                    missing = true;
                    continue;
                }
                for (ImportedSkinWeights& s : p.skin) {
                    float sum = 0.f;
                    for (int k = 0; k < 4; ++k) {
                        if (!(s.weights[k] > 0.f) || !std::isfinite(s.weights[k])) s.weights[k] = 0.f;
                        else if (s.joints[k] >= remap.size()) {
                            s.weights[k] = 0.f;
                            outOfRange   = true;
                        }
                        if (s.weights[k] == 0.f) s.joints[k] = 0;
                        else s.joints[k] = static_cast<uint16_t>(remap[s.joints[k]]);
                        sum += s.weights[k];
                    }
                    if (sum > 1e-6f) {
                        for (float& w : s.weights) w /= sum;
                    } else {
                        s = ImportedSkinWeights{};
                        zeroWeights = true;
                    }
                }
            }
            if (missing) scene->warnings.push_back(label + ": a primitive has no joint weights - bound to the root joint");
            if (outOfRange) scene->warnings.push_back(label + ": joint index beyond its skin - those influences dropped");
            if (zeroWeights) scene->warnings.push_back(label + ": vertices without any weight - bound to the root joint");
        }
    }

    // ── Animations ─────────────────────────────────────────────────────────

    void ReadAnimations(const cgltf_data& data, ImportedScene* scene) {
        std::vector<std::string> names(data.animations_count);
        for (size_t a = 0; a < data.animations_count; ++a)
            if (data.animations[a].name) names[a] = data.animations[a].name;
        const std::vector<std::string> keys = MakeKeys(names, "anim");

        for (size_t a = 0; a < data.animations_count; ++a) {
            const cgltf_animation& animation = data.animations[a];
            const std::string      label     = Label(animation.name, "animation", a);
            ImportedAnimation      out;
            out.name = names[a];
            out.key  = keys[a];

            bool morphWeights = false;
            for (size_t c = 0; c < animation.channels_count; ++c) {
                const cgltf_animation_channel& channel = animation.channels[c];
                const std::string channelLabel = label + " channel " + std::to_string(c);
                if (!channel.target_node || !channel.sampler) continue; // no target: nothing to animate (allowed)

                ImportedChannel ch;
                ch.node = static_cast<uint32_t>(channel.target_node - data.nodes);
                switch (channel.target_path) {
                    case cgltf_animation_path_type_translation: ch.path = ImportedChannelPath::Translation; break;
                    case cgltf_animation_path_type_rotation:    ch.path = ImportedChannelPath::Rotation; break;
                    case cgltf_animation_path_type_scale:       ch.path = ImportedChannelPath::Scale; break;
                    case cgltf_animation_path_type_weights:     morphWeights = true; continue;
                    default: scene->warnings.push_back(channelLabel + ": unknown target path - skipped"); continue;
                }

                const cgltf_animation_sampler& sampler = *channel.sampler;
                switch (sampler.interpolation) {
                    case cgltf_interpolation_type_step:         ch.interpolation = ImportedInterpolation::Step; break;
                    case cgltf_interpolation_type_cubic_spline: ch.interpolation = ImportedInterpolation::CubicSpline; break;
                    default:                                    ch.interpolation = ImportedInterpolation::Linear; break;
                }

                const cgltf_accessor* input  = sampler.input;
                const cgltf_accessor* output = sampler.output;
                const uint32_t        components    = ch.Components();
                const size_t          groupsPerKey  = ch.interpolation == ImportedInterpolation::CubicSpline ? 3 : 1;
                if (!input || !output || input->count == 0 || output->count != input->count * groupsPerKey ||
                    cgltf_num_components(output->type) != components) {
                    scene->warnings.push_back(channelLabel + ": sampler input and output don't match - skipped");
                    continue;
                }

                ch.times.resize(input->count);
                for (size_t k = 0; k < input->count; ++k) cgltf_accessor_read_float(input, k, &ch.times[k], 1);
                bool ordered = true;
                for (size_t k = 0; k < ch.times.size(); ++k)
                    ordered = ordered && std::isfinite(ch.times[k]) && (k == 0 || ch.times[k] >= ch.times[k - 1]);
                if (!ordered) {
                    scene->warnings.push_back(channelLabel + ": key times are not increasing - skipped");
                    continue;
                }

                ch.values.resize(output->count * components);
                for (size_t k = 0; k < output->count; ++k)
                    cgltf_accessor_read_float(output, k, &ch.values[k * components], components);

                out.channels.push_back(std::move(ch));
            }
            if (morphWeights) scene->warnings.push_back(label + ": morph target weights ignored");

            if (out.channels.empty()) {
                scene->warnings.push_back(label + ": no usable channels - skipped");
                continue;
            }
            out.start = out.channels[0].times.front();
            out.end   = out.channels[0].times.back();
            for (const ImportedChannel& ch : out.channels) {
                out.start = std::min(out.start, ch.times.front());
                out.end   = std::max(out.end, ch.times.back());
            }
            scene->animations.push_back(std::move(out));
        }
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

        ImportedScene                      scene;
        std::vector<std::vector<uint32_t>> remaps;
        ReadImages(*data, options, &scene);
        ReadMaterials(*data, &scene);
        ReadSkins(*data, &scene, &remaps);
        ReadMeshes(*data, &scene);
        ReadNodes(*data, &scene);
        FinishSkinnedMeshes(remaps, &scene);
        ReadAnimations(*data, &scene);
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