#include "mesh_registry.hpp"
#include "mesh_loader.hpp"

#include <cstring>
#include <cstdio>

// ── Helpers ────────────────────────────────────────────────────────────────

void MeshRegistry::NormalizePath(char* path) {
    for (char* p = path; *p; ++p)
        if (*p == '\\') *p = '/';
}

uint32_t MeshRegistry::Find(const char* path) const {
    for (uint32_t i = 0; i < MESH_REGISTRY_CAPACITY; ++i) {
        if (m_entries[i].occupied && _stricmp(m_entries[i].path, path) == 0)
            return i;
    }
    return MESH_REGISTRY_CAPACITY; // not found
}

// ── Public API ─────────────────────────────────────────────────────────────

MeshHandle MeshRegistry::Load(const char* path, IRenderer* renderer) {
    if (!path || !renderer) return INVALID_MESH;

    // Normalize path for consistent key comparison
    char normPath[256];
    strncpy_s(normPath, sizeof(normPath), path, sizeof(normPath) - 1);
    NormalizePath(normPath);

    // Return existing handle if already registered
    const uint32_t existing = Find(normPath);
    if (existing < MESH_REGISTRY_CAPACITY)
        return m_entries[existing].handle;

    // Find a free slot
    if (m_count >= MESH_REGISTRY_CAPACITY) {
        fprintf(stderr, "[MeshRegistry] capacity exceeded — cannot load '%s'\n", normPath);
        return INVALID_MESH;
    }

    uint32_t slot = MESH_REGISTRY_CAPACITY;
    for (uint32_t i = 0; i < MESH_REGISTRY_CAPACITY; ++i) {
        if (!m_entries[i].occupied) { slot = i; break; }
    }

    MeshHandle handle = MeshLoader::Load(normPath, renderer);
    if (handle == INVALID_MESH) {
        fprintf(stderr, "[MeshRegistry] failed to load '%s'\n", normPath);
        return INVALID_MESH;
    }

    Entry& e = m_entries[slot];
    strncpy_s(e.path, sizeof(e.path), normPath, sizeof(e.path) - 1);
    e.handle        = handle;
    e.pendingReload = false;
    e.occupied      = true;
    ++m_count;

    printf("[MeshRegistry] loaded '%s' (handle=%u)\n", normPath, handle);
    return handle;
}

MeshHandle MeshRegistry::Get(const char* path) const {
    if (!path) return INVALID_MESH;

    char normPath[256];
    strncpy_s(normPath, sizeof(normPath), path, sizeof(normPath) - 1);
    NormalizePath(normPath);

    const uint32_t idx = Find(normPath);
    return idx < MESH_REGISTRY_CAPACITY ? m_entries[idx].handle : INVALID_MESH;
}

void MeshRegistry::MarkStale(const char* path) {
    if (!path) return;

    char normPath[256];
    strncpy_s(normPath, sizeof(normPath), path, sizeof(normPath) - 1);
    NormalizePath(normPath);

    const uint32_t idx = Find(normPath);
    if (idx < MESH_REGISTRY_CAPACITY) {
        m_entries[idx].pendingReload = true;
        printf("[MeshRegistry] marked stale '%s'\n", normPath);
    }
}

void MeshRegistry::FlushPending(IRenderer* renderer) {
    if (!renderer) return;

    for (uint32_t i = 0; i < MESH_REGISTRY_CAPACITY; ++i) {
        Entry& e = m_entries[i];
        if (!e.occupied || !e.pendingReload) continue;

        e.pendingReload = false;

        MeshHandle newHandle = MeshLoader::Load(e.path, renderer);
        if (newHandle == INVALID_MESH) {
            fprintf(stderr, "[MeshRegistry] hot-reload failed for '%s'\n", e.path);
            continue;
        }

        // Destroy old handle only after new one is ready
        if (e.handle != INVALID_MESH) renderer->DestroyMesh(e.handle);
        e.handle = newHandle;
        printf("[MeshRegistry] hot-reloaded '%s' (handle=%u)\n", e.path, newHandle);
    }
}

void MeshRegistry::Unload(const char* path, IRenderer* renderer) {
    if (!path || !renderer) return;

    char normPath[256];
    strncpy_s(normPath, sizeof(normPath), path, sizeof(normPath) - 1);
    NormalizePath(normPath);

    const uint32_t idx = Find(normPath);
    if (idx >= MESH_REGISTRY_CAPACITY) return; // not registered — no-op

    Entry& e = m_entries[idx];
    if (e.handle != INVALID_MESH) renderer->DestroyMesh(e.handle);
    e = {};
    --m_count;
    printf("[MeshRegistry] unloaded '%s'\n", normPath);
}

void MeshRegistry::Shutdown(IRenderer* renderer) {
    if (!renderer) return;

    for (uint32_t i = 0; i < MESH_REGISTRY_CAPACITY; ++i) {
        Entry& e = m_entries[i];
        if (!e.occupied) continue;
        if (e.handle != INVALID_MESH) renderer->DestroyMesh(e.handle);
        e = {};
    }
    m_count = 0;
}