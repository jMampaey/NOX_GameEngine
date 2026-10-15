#include "selection.hpp"

#include <algorithm>

void Selection::Set(const EntityID entity) {
    m_entities.clear();
    m_primary = INVALID_ENTITY;
    m_anchor  = INVALID_ENTITY;
    if (entity == INVALID_ENTITY) return;
    m_entities.push_back(entity);
    m_primary = entity;
    m_anchor  = entity;
}

void Selection::Add(const EntityID entity) {
    if (entity == INVALID_ENTITY) return;
    if (!Contains(entity)) m_entities.push_back(entity);
    m_primary = entity;
    m_anchor  = entity;
}

void Selection::Toggle(const EntityID entity) {
    if (entity == INVALID_ENTITY) return;
    if (Contains(entity)) Remove(entity);
    else Add(entity);
}

void Selection::Remove(const EntityID entity) {
    const auto it = std::find(m_entities.begin(), m_entities.end(), entity);
    if (it == m_entities.end()) return;
    m_entities.erase(it);
    if (m_primary == entity) m_primary = m_entities.empty() ? INVALID_ENTITY : m_entities.back();
    if (m_anchor == entity) m_anchor = m_primary;
}

void Selection::Clear() {
    m_entities.clear();
    m_primary = INVALID_ENTITY;
    m_anchor  = INVALID_ENTITY;
}

void Selection::SelectRange(const EntityID clicked, const std::vector<EntityID>& order) {
    if (clicked == INVALID_ENTITY) return;

    const auto from = std::find(order.begin(), order.end(), m_anchor);
    const auto to   = std::find(order.begin(), order.end(), clicked);
    if (from == order.end() || to == order.end()) {
        Set(clicked); // no anchor (or the click isn't a row): a plain click
        return;
    }

    const EntityID anchor = m_anchor;
    const auto     first  = std::min(from, to);
    const auto     last   = std::max(from, to);
    m_entities.assign(first, last + 1);
    m_primary = clicked;
    m_anchor  = anchor; // the next Shift+click ranges from the same row
}

void Selection::SetAll(const std::vector<EntityID>& entities) {
    m_entities.clear();
    for (const EntityID e : entities)
        if (e != INVALID_ENTITY && !Contains(e)) m_entities.push_back(e);
    m_primary = m_entities.empty() ? INVALID_ENTITY : m_entities.back();
    m_anchor  = m_primary;
}

void Selection::ClickRow(const EntityID entity, const bool ctrl, const bool shift,
                         const std::vector<EntityID>& order) {
    if (ctrl) Toggle(entity);
    else if (shift) SelectRange(entity, order);
    else Set(entity);
}

void Selection::Click(const EntityID entity, const bool ctrl, const bool shift) {
    if (entity == INVALID_ENTITY) {
        if (!ctrl && !shift) Clear();
        return;
    }
    if (ctrl) Toggle(entity);
    else if (shift) Add(entity);
    else Set(entity);
}

bool Selection::Prune(IScene* scene) {
    if (!scene || m_entities.empty()) return false;

    const size_t before = m_entities.size();
    m_entities.erase(std::remove_if(m_entities.begin(), m_entities.end(),
                                    [scene](const EntityID e) {
                                        return scene->GetEntityUUID(e) == INVALID_ENTITY_UUID;
                                    }),
                     m_entities.end());
    if (m_entities.size() == before) return false;

    if (!Contains(m_primary)) m_primary = m_entities.empty() ? INVALID_ENTITY : m_entities.back();
    if (!Contains(m_anchor)) m_anchor = m_primary;
    return true;
}

bool Selection::Contains(const EntityID entity) const {
    return entity != INVALID_ENTITY && std::find(m_entities.begin(), m_entities.end(), entity) != m_entities.end();
}

std::vector<EntityID> Selection::TopMost(IScene* scene) const {
    std::vector<EntityID> result;
    if (!scene) return result;
    result.reserve(m_entities.size());

    for (const EntityID e : m_entities) {
        bool covered = false;
        for (EntityID p = scene->GetParent(e); p != INVALID_ENTITY; p = scene->GetParent(p)) {
            if (Contains(p)) {
                covered = true;
                break;
            }
        }
        if (!covered) result.push_back(e);
    }
    return result;
}