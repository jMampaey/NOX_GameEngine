#include "d3d12_renderer_internal.hpp"

#include <cstdio>
#include <cstring>
#include <utility>

// ── Shader file loading and compiling ──────────────────────────────────────
// Declared in d3d12_renderer_internal.hpp; used by every pipeline that
// compiles an .hlsl file next to the renderer DLL.

namespace {
    // #include handler for the renderer's shader files. Replaces the standard
    // file include handler, which passes an included file to the compiler
    // byte for byte: a UTF-8 byte-order mark (added by some editors and
    // Windows tools, invisible when you look at the file) then fails as
    // "X3000: Illegal character" at line 1, column 1 of the include. The
    // main file has the same problem: CompileShaderFile below strips it there.
    // Includes are looked up next to this DLL, like the shaders themselves.
    class ShaderIncludeHandler final : public ID3DInclude {
    public:
        HRESULT __stdcall Open(D3D_INCLUDE_TYPE, LPCSTR fileName, LPCVOID, LPCVOID* outData,
                               UINT* outBytes) override {
            if (!fileName || !outData || !outBytes) return E_INVALIDARG;

            // Shader file names are ASCII: widen them byte by byte
            std::wstring wideName;
            for (const char* c = fileName; *c; ++c) wideName.push_back(static_cast<wchar_t>(static_cast<unsigned char>(*c)));

            std::vector<uint8_t> bytes;
            if (!nox::render::d3d12::ReadFileW(nox::render::d3d12::PathNextToRenderer(wideName.c_str()), bytes)) {
                printf("Renderer: shader include '%s' not found next to the renderer DLL\n", fileName);
                return E_FAIL;
            }

            const size_t bom  = (bytes.size() >= 3 && bytes[0] == 0xEF && bytes[1] == 0xBB && bytes[2] == 0xBF) ? 3 : 0;
            const size_t size = bytes.size() - bom;
            char*        data = new char[size > 0 ? size : 1];
            if (size > 0) memcpy(data, bytes.data() + bom, size);

            *outData  = data;
            *outBytes = static_cast<UINT>(size);
            return S_OK;
        }

        HRESULT __stdcall Close(LPCVOID data) override {
            delete[] static_cast<const char*>(data);
            return S_OK;
        }
    };
}

namespace nox::render::d3d12 {

    std::wstring PathNextToRenderer(const wchar_t* fileName) {
        HMODULE self = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCWSTR>(&PathNextToRenderer), &self);

        wchar_t modulePath[MAX_PATH] = {};
        const DWORD length = GetModuleFileNameW(self, modulePath, MAX_PATH);
        if (length == 0 || length >= MAX_PATH) return fileName; // fall back to the working directory

        std::wstring path(modulePath, length);
        const size_t slash = path.find_last_of(L"\\/");
        return slash == std::wstring::npos ? std::wstring(fileName) : path.substr(0, slash + 1) + fileName;
    }

    bool ReadFileW(const std::wstring& path, std::vector<uint8_t>& out) {
        FILE* f = nullptr;
        if (_wfopen_s(&f, path.c_str(), L"rb") != 0 || !f) return false;

        bool                 ok = false;
        std::vector<uint8_t> bytes;
        if (fseek(f, 0, SEEK_END) == 0) {
            const long size = ftell(f);
            if (size > 0 && size <= 16L * 1024L * 1024L && fseek(f, 0, SEEK_SET) == 0) {
                bytes.resize(static_cast<size_t>(size));
                ok = fread(bytes.data(), 1, bytes.size(), f) == bytes.size();
            }
        }
        fclose(f);

        if (ok) out = std::move(bytes);
        return ok;
    }

    HRESULT CompileShaderFile(const wchar_t* fileName, const char* entryPoint, const char* target,
                              ID3DBlob** outCode, ID3DBlob** outErrors, const D3D_SHADER_MACRO* defines) {
        const std::wstring path = PathNextToRenderer(fileName);

        std::vector<uint8_t> bytes;
        if (!ReadFileW(path, bytes)) return HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND);
        const size_t bom = (bytes.size() >= 3 && bytes[0] == 0xEF && bytes[1] == 0xBB && bytes[2] == 0xBF) ? 3 : 0;

        // The path as the compiler's "file name" in error messages
        char sourceName[MAX_PATH * 2] = {};
        WideCharToMultiByte(CP_ACP, 0, path.c_str(), -1, sourceName, sizeof(sourceName), nullptr, nullptr);

        ShaderIncludeHandler includes;
        return D3DCompile(bytes.data() + bom, bytes.size() - bom, sourceName, defines, &includes, entryPoint,
                          target, kShaderCompileFlags, 0, outCode, outErrors);
    }

} // namespace nox::render::d3d12