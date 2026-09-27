#include "asset_database.hpp"

#include <cstring>
#include <filesystem>
#include <system_error>

bool AssetDatabase::Scan(const char* sourceRoot, const char* cookedDir) {
    m_table.clear();
    m_warnings.clear();
    if (!sourceRoot || !cookedDir) return false;

    std::error_code error;
    if (!std::filesystem::is_directory(sourceRoot, error)) {
        m_warnings.push_back(std::string("source folder '") + sourceRoot + "' does not exist");
        return false;
    }

    const AssetScanner scanner(sourceRoot, cookedDir);
    AssetScanResult result = scanner.Scan(m_table);
    m_warnings = std::move(result.warnings);
    return true;
}

const AssetRecord* AssetDatabase::Find(const AssetID id) const { return FindRecord(m_table, id); }

const AssetRecord* AssetDatabase::FindBySourcePath(const char* relativePath) const {
    if (!relativePath) return nullptr;

    std::string wanted = relativePath;
    for (char& c : wanted)
        if (c == '\\') c = '/';

    for (const AssetRecord& record : m_table)
        if (_stricmp(record.sourcePath.c_str(), wanted.c_str()) == 0) return &record;
    return nullptr;
}

std::string AssetDatabase::DisplayName(const AssetRecord& record) {
    const std::string& path  = record.sourcePath;
    const size_t       slash = path.find_last_of('/');
    const size_t       start = slash == std::string::npos ? 0 : slash + 1;
    const size_t       dot   = path.find_last_of('.');
    const size_t       end   = (dot == std::string::npos || dot < start) ? path.size() : dot;
    return path.substr(start, end - start);
}