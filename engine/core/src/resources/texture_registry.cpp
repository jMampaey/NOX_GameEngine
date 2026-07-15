#include "texture_registry.hpp"
#include "texture_loader.hpp"

#include <cstring>
#include <cstdio>

// ── Helpers ────────────────────────────────────────────────────────────────

void TextureRegistry::NormalizePath(char* path) {
    for (char* p = path; *p; ++p)
        if (*p == '\\') *p = '/';
}

uint32_t TextureRegistry::Find(const char* path) const {
    for (uint32_t i = 0; i < k_texture_registry_capacity; ++i) {
        if (m_entries[i].occupied && _stricmp(m_entries[i].path, path) == 0)
            return i;
    }
    return k_texture_registry_capacity;
}

// ── Public API ─────────────────────────────────────────────────────────────

TextureHandle TextureRegistry::Load(const char* path, IRenderer* renderer) {
    if (!path || !renderer) return INVALID_TEXTURE;

    char normPath[256];
    strncpy_s(normPath, sizeof(normPath), path, sizeof(normPath) - 1);
    NormalizePath(normPath);

    // Return existing handle if already registered
    const uint32_t existing = Find(normPath);
    if (existing < k_texture_registry_capacity)
        return m_entries[existing].handle;

    if (m_count >= k_texture_registry_capacity) {
        fprintf(stderr, "[TextureRegistry] capacity exceeded — cannot load '%s'\n", normPath);
        return INVALID_TEXTURE;
    }

    uint32_t slot = k_texture_registry_capacity;
    for (uint32_t i = 0; i < k_texture_registry_capacity; ++i) {
        if (!m_entries[i].occupied) { slot = i; break; }
    }

    TextureHandle handle = TextureLoader::Load(normPath, renderer);
    if (handle == INVALID_TEXTURE) {
        fprintf(stderr, "[TextureRegistry] failed to load '%s'\n", normPath);
        return INVALID_TEXTURE;
    }

    Entry& e = m_entries[slot];
    strncpy_s(e.path, sizeof(e.path), normPath, sizeof(e.path) - 1);
    e.handle        = handle;
    e.pendingReload = false;
    e.occupied      = true;
    ++m_count;

    printf("[TextureRegistry] loaded '%s' (handle=%u)\n", normPath, handle);
    return handle;
}

TextureHandle TextureRegistry::Get(const char* path) const {
    if (!path) return INVALID_TEXTURE;

    char normPath[256];
    strncpy_s(normPath, sizeof(normPath), path, sizeof(normPath) - 1);
    NormalizePath(normPath);

    const uint32_t idx = Find(normPath);
    return idx < k_texture_registry_capacity ? m_entries[idx].handle : INVALID_TEXTURE;
}

void TextureRegistry::MarkStale(const char* path) {
    if (!path) return;

    char normPath[256];
    strncpy_s(normPath, sizeof(normPath), path, sizeof(normPath) - 1);
    NormalizePath(normPath);

    const uint32_t idx = Find(normPath);
    if (idx < k_texture_registry_capacity) {
        m_entries[idx].pendingReload = true;
        printf("[TextureRegistry] marked stale '%s'\n", normPath);
    }
}

void TextureRegistry::FlushPending(IRenderer* renderer) {
    if (!renderer) return;

    for (uint32_t i = 0; i < k_texture_registry_capacity; ++i) {
        Entry& e = m_entries[i];
        if (!e.occupied || !e.pendingReload) continue;

        e.pendingReload = false;

        TextureHandle newHandle = TextureLoader::Load(e.path, renderer);
        if (newHandle == INVALID_TEXTURE) {
            fprintf(stderr, "[TextureRegistry] hot-reload failed for '%s'\n", e.path);
            continue;
        }

        if (e.handle != INVALID_TEXTURE) renderer->DestroyTexture(e.handle);
        e.handle = newHandle;
        printf("[TextureRegistry] hot-reloaded '%s' (handle=%u)\n", e.path, newHandle);
    }
}

void TextureRegistry::Unload(const char* path, IRenderer* renderer) {
    if (!path || !renderer) return;

    char normPath[256];
    strncpy_s(normPath, sizeof(normPath), path, sizeof(normPath) - 1);
    NormalizePath(normPath);

    const uint32_t idx = Find(normPath);
    if (idx >= k_texture_registry_capacity) return; // not registered — no-op

    Entry& e = m_entries[idx];
    if (e.handle != INVALID_TEXTURE) renderer->DestroyTexture(e.handle);
    e = {};
    --m_count;
    printf("[TextureRegistry] unloaded '%s'\n", normPath);
}

void TextureRegistry::Shutdown(IRenderer* renderer) {
    if (!renderer) return;

    for (uint32_t i = 0; i < k_texture_registry_capacity; ++i) {
        Entry& e = m_entries[i];
        if (!e.occupied) continue;
        if (e.handle != INVALID_TEXTURE) renderer->DestroyTexture(e.handle);
        e = {};
    }
    m_count = 0;
}