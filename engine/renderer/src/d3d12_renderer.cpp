#include "d3d12_renderer.hpp"

#include "color_math.hpp"
#include "debug_line_budget.hpp"
#include "math.hpp"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

namespace {
    // Shader compile flags shared by every D3DCompile / D3DCompileFromFile call.
    // Debug:   embed debug info and skip optimisation, so RenderDoc and PIX can
    //          step through the HLSL source and inspect every variable.
    // Release: full optimisation, no debug info.
    // _DEBUG is set by MSVC's debug runtime (/MDd) — the same switch the D3D12
    // debug layer uses in CreateDevice.
#ifdef _DEBUG
    constexpr UINT kShaderCompileFlags = D3DCOMPILE_DEBUG | D3DCOMPILE_SKIP_OPTIMIZATION;
#else
    constexpr UINT kShaderCompileFlags = D3DCOMPILE_OPTIMIZATION_LEVEL3;
#endif

    // Debug text: pixel height at scale 1, the scale range, and how far a
    // label is pulled towards the camera so one anchored on a surface doesn't
    // z-fight with it (world units, at most half the distance to the camera)
    constexpr float kDebugTextBaseSize = 16.0f;
    constexpr float kDebugTextMinScale = 0.5f;
    constexpr float kDebugTextMaxScale = 4.0f;
    constexpr float kDebugTextDepthBias = 0.05f;

    // Mesh root signature slots (CreateMeshPipeline). The outline mask PSOs
    // share this root signature.
    constexpr UINT kMeshSlotFrame     = 0; // root CBV b0: FrameConstants
    constexpr UINT kMeshSlotTexture   = 1; // descriptor table t0: base colour
    constexpr UINT kMeshSlotDraw      = 2; // root CBV b1: DrawConstants
    constexpr UINT kMeshSlotLights    = 3; // root SRV t5: the view's point lights
    constexpr UINT kMeshSlotMetalRough = 4; // descriptor table t1: metallic-roughness
    constexpr UINT kMeshSlotNormal    = 5; // descriptor table t2: normal map
    constexpr UINT kMeshSlotOcclusion = 6; // descriptor table t3: occlusion
    constexpr UINT kMeshSlotEmissive  = 7; // descriptor table t4: emissive
    constexpr UINT kMeshRootParams    = 8;

    // The background of every view, as linear scene colour: sRGB (0.1, 0.1,
    // 0.15), the old display clear colour, decoded. It goes through the
    // tonemap like everything else, so on screen it is a little darker.
    constexpr float kHdrClearColor[4] = {0.010023f, 0.010023f, 0.019608f, 1.0f};

    // The debug font next to the DLL: nox::debugtext::kFontFileName, wide
    constexpr const wchar_t* kDebugFontFileName = L"JetBrainsMono-Regular.ttf";

    // Full path of a file next to THIS DLL (engine.renderer.dll). CMake copies
    // the shaders there. Resolving against the DLL — not the working
    // directory — means a changed working directory (a file dialog, a
    // different launcher, a test runner) can't make the shader "not found".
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

    // Whole file by wide path (the bin folder may have non-ASCII characters).
    // Same limits as nox::debugtext::LoadFontFile: not empty, at most 16 MB.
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
            if (!ReadFileW(PathNextToRenderer(wideName.c_str()), bytes)) {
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

    // Compiles a shader file that lives next to this DLL. The file is read
    // here, any UTF-8 byte-order mark stripped, and compiled from memory:
    // neither D3DCompileFromFile nor the standard include handler skips a
    // BOM ("X3000: Illegal character" at 1,1), and editors on Windows add
    // one easily. Errors name the full path, like D3DCompileFromFile did.
    // A missing file returns ERROR_FILE_NOT_FOUND with no error blob.
    // defines: optional, null-terminated D3D_SHADER_MACRO list (the Masked
    // mesh pipeline builds PSMain with NOX_ALPHA_MASK=1)
    HRESULT CompileShaderFile(const wchar_t* fileName, const char* entryPoint, const char* target,
                              ID3DBlob** outCode, ID3DBlob** outErrors,
                              const D3D_SHADER_MACRO* defines = nullptr) {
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
}

bool D3D12Renderer::Init(void* windowHandle, const uint32_t width, const uint32_t height) {
    m_hwnd = static_cast<HWND>(windowHandle);
    m_width = width;
    m_height = height;

    if (!CreateDevice()) {
        printf("Renderer: CreateDevice failed\n");
        return false;
    }
    if (!CreateCommandQueue()) {
        printf("Renderer: CreateCommandQueue failed\n");
        return false;
    }
    if (!CreateSwapChain()) {
        printf("Renderer: CreateSwapChain failed\n");
        return false;
    }
    if (!CreateRTVHeap()) {
        printf("Renderer: CreateRTVHeap failed\n");
        return false;
    }
    if (!CreateCommandAllocatorAndList()) {
        printf("Renderer: CreateCommandAllocatorAndList failed\n");
        return false;
    }
    if (!CreateFence()) {
        printf("Renderer: CreateFence failed\n");
        return false;
    }
    if (!CreateTimestampQueryHeap()) {
        // Non-fatal — GPU timing just won't be available
        printf("Renderer: timestamp queries unavailable\n");
    }
    if (!CreateConstantBuffers()) {
        printf("Renderer: CreateConstantBuffers failed\n");
        return false;
    }

    if (!CreateMeshPipeline()) {
        printf("Renderer: CreateMeshPipeline failed\n");
        return false;
    }
    // Non-fatal — without it every view draws in one pass, as before
    if (!CreateDepthPrepassPipelines()) printf("Renderer: depth prepass unavailable - single pass\n");
    // Fatal: without it no view would ever show its scene
    if (!CreateTonemapPipeline()) {
        printf("Renderer: CreateTonemapPipeline failed\n");
        return false;
    }
    if (!CreateDebugPipeline()) {
        printf("Renderer: CreateDebugPipeline failed\n");
        return false;
    }
    if (!CreateTextureHeap()) {
        printf("Renderer: CreateTextureHeap failed\n");
        return false;
    }
    if (!CreateWhiteTexture()) {
        printf("Renderer: CreateWhiteTexture failed\n");
        return false;
    }
    if (!CreateOutlinePipeline()) {
        // Non-fatal — selection outlines just won't be drawn
        printf("Renderer: outline pipeline unavailable\n");
    }
    // Non-fatal — debug text just won't be drawn. The atlas after the
    // texture heap: its SRV has a fixed slot there
    if (!CreateDebugTextPipeline()) printf("Renderer: debug text pipeline unavailable\n");
    else BakeDebugTextAtlas(); // logs why if it fails

    // Non-fatal — editor billboards just won't be drawn (Scene view icons)
    if (!CreateBillboardPipeline()) printf("Renderer: billboard pipeline unavailable\n");

    // DEFAULT_VIEW — the legacy *Offscreen calls use it. After the texture
    // heap: each view puts its outline-mask SRV in it
    if (CreateView(width, height) != DEFAULT_VIEW) {
        printf("Renderer: creating the default view failed\n");
        return false;
    }

    // Default camera: identity view, identity proj — replaced by SetCamera each frame
    m_viewMatrix = Math::Identity();
    m_projMatrix = Math::Identity();

    printf("Init: default view %ux%u\n", m_views[DEFAULT_VIEW].width, m_views[DEFAULT_VIEW].height);

    return true;
}

void D3D12Renderer::BeginFrame() {
    m_frameInFlight = true;
    // ── Read back GPU timestamps from the previous frame ───────────────────
    // By the time we reach BeginFrame the fence for m_frameIndex has already
    // been waited on (at the end of the previous EndFrame for this buffer slot),
    // so the GPU has finished writing the resolve results and they are safe to read.
    if (m_timestampsReady && m_timestampData && m_gpuTimestampFreq > 0) {
        const uint32_t base = m_frameIndex * TIMESTAMPS_PER_FRAME;
        const uint64_t begin = m_timestampData[base + 0];
        const uint64_t end = m_timestampData[base + 1];
        if (end > begin) {
            m_lastGPUFrameTimeMs = static_cast<float>(end - begin) / static_cast<float>(m_gpuTimestampFreq) * 1000.f;
        }

        // This slot's pass marks, from the same frame
        if (m_passMarkCount[m_frameIndex] > 0) {
            float passMs[kRenderPassCount] = {};
            nox::render::SumPassTimes(m_passMarks[m_frameIndex], &m_timestampData[base + FRAME_TIMESTAMPS],
                                      m_passMarkCount[m_frameIndex], m_gpuTimestampFreq, passMs);
            m_passTimings.Add(passMs, m_lastGPUFrameTimeMs);
        }
    }
    m_passMarkCount[m_frameIndex] = 0; // this frame records its own
    m_stampListsUsed              = 0;
    m_currentPass                 = nox::render::kPassMarkEnd;
    m_culler.BeginFrame(); // last frame's culling counts become GetCullingStats

    // Reset per-frame scratch — all temporary allocations from last frame
    // are reclaimed in one go, with no individual frees needed.
    m_scratchAllocator.Reset();
    m_pendingListData = static_cast<ID3D12CommandList**>(m_scratchAllocator.Allocate(
        sizeof(ID3D12CommandList*) * MAX_PENDING_LISTS, alignof(ID3D12CommandList*)));
    m_pendingListCount = 0;

    // This frame's line and text buffers are free again (EndFrame waited on
    // their fence); the budgets are shared by every view drawn this frame
    m_debugLineUsed   = 0;
    m_debugTextGlyphs = 0;
    m_billboardsUsed  = 0;

    // Same for this frame's constant ring
    m_constantRings[m_frameIndex].Reset();
    m_constantOverflowWarned = false;
    m_frameConstantsAddress  = 0;
    m_lateMeshWarned         = false;

    m_commandAllocators[m_frameIndex]->Reset();
    m_commandList->Reset(m_commandAllocators[m_frameIndex].Get(), nullptr);

    // ── Timestamp begin ────────────────────────────────────────────────────
    // Recorded at the very start of the main command list so it brackets all
    // GPU work for this frame. The matching end stamp is in the transition list
    // at the tail of EndFrame(), after all other lists have been submitted.
    const uint32_t ts_base = m_frameIndex * TIMESTAMPS_PER_FRAME;
    if (m_timestampHeap) { m_commandList->EndQuery(m_timestampHeap.Get(), D3D12_QUERY_TYPE_TIMESTAMP, ts_base + 0); }

    TransitionBarrier(m_commandList.Get(), m_renderTargets[m_frameIndex].Get(), D3D12_RESOURCE_STATE_PRESENT,
                      D3D12_RESOURCE_STATE_RENDER_TARGET);

    D3D12_CPU_DESCRIPTOR_HANDLE rtv = CurrentRTV();
    m_commandList->OMSetRenderTargets(1, &rtv, FALSE, nullptr);

    m_pendingListData[m_pendingListCount++] = m_commandList.Get();
}

void D3D12Renderer::Clear(const float r, const float g, const float b) {
    const float colour[4] = {r, g, b, 1.0f};
    m_commandList->ClearRenderTargetView(CurrentRTV(), colour, 0, nullptr);

    // Back buffer list is done — close it so the offscreen list can follow
    m_commandList->Close();
}

// ── Views ──────────────────────────────────────────────────────────────────

ViewHandle D3D12Renderer::CreateView(uint32_t width, uint32_t height) {
    if (m_frameInFlight) {
        printf("Renderer: CreateView called between BeginFrame and EndFrame - ignored\n");
        return INVALID_VIEW;
    }
    if (width == 0) width = 1;
    if (height == 0) height = 1;

    for (ViewHandle handle = 0; handle < MAX_VIEWS; ++handle) {
        RenderView& view = m_views[handle];
        if (view.alive) continue;

        char name[32];
        snprintf(name, sizeof(name), "view %u", handle);
        if (!CreatePerFrameAllocators(view.allocators, view.list, name) || !CreateViewTargets(view, width, height)) {
            printf("Renderer: CreateView %ux%u failed\n", width, height);
            view = {};
            return INVALID_VIEW;
        }
        view.alive = true;
        return handle;
    }

    printf("Renderer: CreateView failed - all %u views in use\n", MAX_VIEWS);
    return INVALID_VIEW;
}

void D3D12Renderer::DestroyView(const ViewHandle view) {
    if (!IsLiveView(view) || view == DEFAULT_VIEW) return;
    if (m_frameInFlight) {
        printf("Renderer: DestroyView called between BeginFrame and EndFrame - ignored\n");
        return;
    }
    WaitForGPU(); // its list may still be executing
    m_views[view] = {};
}

bool D3D12Renderer::ViewNeedsResize(const ViewHandle view, uint32_t width, uint32_t height) const {
    if (!IsLiveView(view)) return false;
    if (width == 0) width = 1;
    if (height == 0) height = 1;
    const RenderView& v = m_views[view];
    return !v.target || v.width != width || v.height != height;
}

bool D3D12Renderer::ResizeView(const ViewHandle view, uint32_t width, uint32_t height) {
    if (!IsLiveView(view)) return false;
    if (!ViewNeedsResize(view, width, height)) return true;
    if (m_frameInFlight) {
        printf("Renderer: ResizeView called between BeginFrame and EndFrame - ignored\n");
        return false;
    }
    if (width == 0) width = 1;
    if (height == 0) height = 1;

    WaitForGPU(); // the old target may still be sampled by an in-flight frame
    RenderView& v = m_views[view];
    v.target.Reset();
    v.rtvHeap.Reset();
    v.srvHeap.Reset();
    v.hdr.Reset();
    v.hdrRtvHeap.Reset();
    v.depth.Reset();
    v.dsvHeap.Reset();
    v.mask.Reset();
    v.maskRtvHeap.Reset();
    return CreateViewTargets(v, width, height);
}

void D3D12Renderer::BeginView(const ViewHandle view) {
    if (m_currentList) {
        printf("Renderer: BeginView(%u) while view %u is still open - call EndView first\n", view, m_currentView);
        return;
    }
    if (!IsLiveView(view) || !m_views[view].target) return;

    RenderView& v = m_views[view];

    // Its allocator is reset below: a second BeginView in the same frame would
    // reset it while the first recording is still waiting to execute
    if (v.lastBegunFrame == m_fenceValue) {
        printf("Renderer: BeginView(%u) called twice in one frame - ignored\n", view);
        return;
    }
    v.lastBegunFrame = m_fenceValue;

    v.allocators[m_frameIndex]->Reset();
    v.list->Reset(v.allocators[m_frameIndex].Get(), nullptr);

    // Both colour targets become render targets: the HDR one now, the display
    // one when TonemapCurrentView writes it (every pixel, so no clear needed)
    TransitionBarrier(v.list.Get(), v.target.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                      D3D12_RESOURCE_STATE_RENDER_TARGET);
    TransitionBarrier(v.list.Get(), v.hdr.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                      D3D12_RESOURCE_STATE_RENDER_TARGET);

    // The scene phase: meshes draw into the HDR target
    D3D12_CPU_DESCRIPTOR_HANDLE hdrRtv = v.hdrRtvHeap->GetCPUDescriptorHandleForHeapStart();
    D3D12_CPU_DESCRIPTOR_HANDLE dsv    = v.dsvHeap->GetCPUDescriptorHandleForHeapStart();

    v.list->OMSetRenderTargets(1, &hdrRtv, FALSE, &dsv);
    v.list->ClearRenderTargetView(hdrRtv, kHdrClearColor, 0, nullptr);
    v.list->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, nullptr);

    D3D12_VIEWPORT vp = {0, 0, (float) v.width, (float) v.height, 0, 1};
    D3D12_RECT scissor = {0, 0, (LONG) v.width, (LONG) v.height};
    v.list->RSSetViewports(1, &vp);
    v.list->RSSetScissorRects(1, &scissor);

    m_currentList = v.list.Get();
    m_currentView = view;
    m_viewTonemapped = false;
    m_viewMode       = ViewMode::Lit; // per view: SetViewMode follows if the view wants another
    m_culler.ResetView();             // no culling until this view's SetCamera
    m_meshQueue.Clear();              // this view's draws only
    m_currentPass    = nox::render::kPassMarkEnd;
    MarkPass(RenderPass::Shading); // the clears, and the whole scene phase without the prepass

    // Each view writes its own FrameConstants (its camera follows in SetCamera)
    m_frameConstantsAddress = 0;
}

void D3D12Renderer::EndView() {
    if (!m_currentList) return;
    RenderView& v = m_views[m_currentView];

    // A view without overlays still needs its scene in the display target
    TonemapCurrentView();
    MarkPass(nox::render::kPassMarkEnd); // before the close: the view's last timestamp

    TransitionBarrier(m_currentList, v.target.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET,
                      D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    m_currentList->Close();

    // Inserted after the back buffer clear list, before ImGui
    if (m_pendingListCount < MAX_PENDING_LISTS) m_pendingListData[m_pendingListCount++] = m_currentList;
    else printf("Renderer: too many command lists this frame - view %u dropped\n", m_currentView);

    m_currentList = nullptr;
    m_currentView = INVALID_VIEW;
    m_viewTonemapped = false;
    m_frameConstantsAddress = 0;
}

void D3D12Renderer::CopyViewSRVTo(const ViewHandle view, void* outCpuHandle) const {
    if (!IsLiveView(view) || !m_views[view].srvHeap || !outCpuHandle) return;
    // The view's SRV heap is NOT shader-visible, so it is CPU-readable and valid as a copy source
    const auto src = m_views[view].srvHeap->GetCPUDescriptorHandleForHeapStart();
    D3D12_CPU_DESCRIPTOR_HANDLE dst;
    memcpy(&dst, outCpuHandle, sizeof(D3D12_CPU_DESCRIPTOR_HANDLE));
    m_device->CopyDescriptorsSimple(1, dst, src, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
}

void D3D12Renderer::PresentView(const ViewHandle view) {
    if (!m_frameInFlight) {
        printf("Renderer: PresentView called outside BeginFrame/EndFrame - ignored\n");
        return;
    }
    m_presentView = view;
}

void D3D12Renderer::SubmitCommandList(void* commandList) {
    if (!commandList || m_pendingListCount >= MAX_PENDING_LISTS) return;
    auto* list = static_cast<ID3D12CommandList*>(commandList);

    // Timed as Editor UI: a stamp list before and after it. Both marks or
    // neither, so an interval never runs into whatever comes next.
    const uint32_t marks = m_passMarkCount[m_frameIndex];
    const bool     timed = m_frameInFlight && m_timestampHeap && m_stampListsUsed + 2 <= kStampLists &&
                           m_pendingListCount + 3 <= MAX_PENDING_LISTS &&
                           nox::render::PassMarkFits(marks, static_cast<uint32_t>(RenderPass::EditorUI)) &&
                           nox::render::PassMarkFits(marks + 1, nox::render::kPassMarkEnd);
    if (!timed) {
        m_pendingListData[m_pendingListCount++] = list;
        return;
    }

    ID3D12CommandList* before = RecordStampList(static_cast<uint32_t>(RenderPass::EditorUI));
    ID3D12CommandList* after  = before ? RecordStampList(nox::render::kPassMarkEnd) : nullptr;
    if (before) m_pendingListData[m_pendingListCount++] = before;
    m_pendingListData[m_pendingListCount++] = list;
    if (after) m_pendingListData[m_pendingListCount++] = after;
}

ID3D12CommandList* D3D12Renderer::RecordStampList(const uint32_t mark) {
    if (m_stampListsUsed >= kStampLists) return nullptr;
    uint32_t& used = m_passMarkCount[m_frameIndex];
    if (used >= nox::render::kMaxPassMarks) return nullptr;

    const uint32_t i = m_stampListsUsed++;
    m_stampAllocators[i][m_frameIndex]->Reset(); // EndFrame waited on this slot's fence
    ID3D12GraphicsCommandList* list = m_stampLists[i].Get();
    list->Reset(m_stampAllocators[i][m_frameIndex].Get(), nullptr);

    const uint32_t query = m_frameIndex * TIMESTAMPS_PER_FRAME + FRAME_TIMESTAMPS + used;
    list->EndQuery(m_timestampHeap.Get(), D3D12_QUERY_TYPE_TIMESTAMP, query);
    list->Close();
    m_passMarks[m_frameIndex][used++] = mark;
    return list;
}

void D3D12Renderer::EndFrame() {
    m_transitionAllocators[m_frameIndex]->Reset();
    m_transitionList->Reset(m_transitionAllocators[m_frameIndex].Get(), nullptr);

    // ── PresentView: the view's colour target over the back buffer ─────────
    // Recorded here, in the last list of the frame, so it runs after every
    // view has been drawn. Same format (R8G8B8A8_UNORM) and size, so it is one
    // CopyResource between two pairs of barriers.
    if (IsLiveView(m_presentView) && m_views[m_presentView].target) {
        RenderView& v = m_views[m_presentView];
        if (v.width == m_width && v.height == m_height) {
            ID3D12Resource* backBuffer = m_renderTargets[m_frameIndex].Get();
            TransitionBarrier(m_transitionList.Get(), backBuffer, D3D12_RESOURCE_STATE_RENDER_TARGET,
                              D3D12_RESOURCE_STATE_COPY_DEST);
            TransitionBarrier(m_transitionList.Get(), v.target.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                              D3D12_RESOURCE_STATE_COPY_SOURCE);
            m_transitionList->CopyResource(backBuffer, v.target.Get());
            TransitionBarrier(m_transitionList.Get(), v.target.Get(), D3D12_RESOURCE_STATE_COPY_SOURCE,
                              D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            TransitionBarrier(m_transitionList.Get(), backBuffer, D3D12_RESOURCE_STATE_COPY_DEST,
                              D3D12_RESOURCE_STATE_RENDER_TARGET);
            m_presentSizeWarned = false;
        } else if (!m_presentSizeWarned) {
            printf("Renderer: PresentView skipped - view %u is %ux%u, the window %ux%u (ResizeView it)\n",
                   m_presentView, v.width, v.height, m_width, m_height);
            m_presentSizeWarned = true;
        }
    }
    m_presentView = INVALID_VIEW;

    TransitionBarrier(m_transitionList.Get(), m_renderTargets[m_frameIndex].Get(), D3D12_RESOURCE_STATE_RENDER_TARGET,
                      D3D12_RESOURCE_STATE_PRESENT);

    // ── Timestamp end + resolve ────────────────────────────────────────────
    // The begin stamp was recorded at the start of BeginFrame(). The end stamp
    // goes here — at the tail of the transition list, after the RT→PRESENT
    // barrier, so it brackets everything submitted this frame. Resolve lives
    // in the same list so we need only one ExecuteCommandLists call and can
    // remove the old dedicated resolve list entirely.
    const uint32_t ts_base = m_frameIndex * TIMESTAMPS_PER_FRAME;
    if (m_timestampHeap && m_timestampReadback) {
        m_transitionList->EndQuery(m_timestampHeap.Get(), D3D12_QUERY_TYPE_TIMESTAMP, ts_base + 1);
        // Only the queries this frame wrote: the frame's two and its pass marks
        m_transitionList->ResolveQueryData(m_timestampHeap.Get(), D3D12_QUERY_TYPE_TIMESTAMP, ts_base,
                                           FRAME_TIMESTAMPS + m_passMarkCount[m_frameIndex],
                                           m_timestampReadback.Get(), ts_base * sizeof(uint64_t));
        m_timestampsReady = true;
    }

    m_transitionList->Close();
    m_pendingListData[m_pendingListCount++] = m_transitionList.Get();

    m_commandQueue->ExecuteCommandLists(m_pendingListCount, m_pendingListData);

    HRESULT device_hr = m_device->GetDeviceRemovedReason();
    if (FAILED(device_hr)) printf("DEVICE REMOVED after ExecuteCommandLists: 0x%08lX\n", device_hr);

    HRESULT present_hr = m_swapChain->Present(1, 0);
    if (FAILED(present_hr)) printf("Present FAILED: 0x%08lX\n", present_hr);

    // Signal the fence for this frame and record which value belongs to this buffer
    m_frameFenceValues[m_frameIndex] = m_fenceValue;
    m_commandQueue->Signal(m_fence.Get(), m_fenceValue);
    ++m_fenceValue;

    // Advance to the next back buffer
    m_frameIndex = m_swapChain->GetCurrentBackBufferIndex();

    // Wait only if the GPU hasn't finished with this buffer's previous frame yet.
    // After this wait, everything indexed by m_frameIndex (constant ring, debug
    // line and text buffers, allocators) is free for the next BeginFrame.
    const uint64_t required = m_frameFenceValues[m_frameIndex];
    if (m_fence->GetCompletedValue() < required) {
        m_fence->SetEventOnCompletion(required, m_fenceEvent);
        WaitForSingleObject(m_fenceEvent, INFINITE);
    }

    m_frameInFlight = false;
    FlushDeferredDestroys();
}

void D3D12Renderer::FlushDeferredDestroys() {
    if (m_deferredMeshDestroys.empty() && m_deferredTextureDestroys.empty()) return;

    WaitForGPU(); // the frame that may still reference them has to finish first
    for (const MeshHandle mesh : m_deferredMeshDestroys) m_meshes[mesh] = {};
    for (const TextureHandle texture : m_deferredTextureDestroys) m_textures[texture] = {};
    m_deferredMeshDestroys.clear();
    m_deferredTextureDestroys.clear();
}

void D3D12Renderer::Resize(const uint32_t width, const uint32_t height) {
    if (width == m_width && height == m_height) return;
    if (m_frameInFlight) {
        printf("Renderer: Resize called between BeginFrame and EndFrame - ignored\n");
        return;
    }

    // Full flush needed here — we're about to release all render target resources
    WaitForGPU();

    for (auto& rt: m_renderTargets) rt.Reset();

    HRESULT hr = m_swapChain->ResizeBuffers(FRAME_COUNT, width, height, DXGI_FORMAT_R8G8B8A8_UNORM, 0);
    if (FAILED(hr)) {
        printf("Renderer: ResizeBuffers failed 0x%08lX\n", hr);
        return;
    }

    m_width = width;
    m_height = height;

    D3D12_CPU_DESCRIPTOR_HANDLE handle = m_rtvHeap->GetCPUDescriptorHandleForHeapStart();
    for (uint32_t i = 0; i < FRAME_COUNT; ++i) {
        hr = m_swapChain->GetBuffer(i, IID_PPV_ARGS(&m_renderTargets[i]));
        if (FAILED(hr)) {
            printf("Renderer: GetBuffer(%u) failed 0x%08lX\n", i, hr);
            return;
        }
        m_device->CreateRenderTargetView(m_renderTargets[i].Get(), nullptr, handle);
        handle.ptr += m_rtvDescriptorSize;
    }

    m_frameIndex = m_swapChain->GetCurrentBackBufferIndex();

    // Reset per-frame fence values — after a resize the buffers are new,
    // so there's no prior GPU work to wait for on either slot
    for (uint64_t& v: m_frameFenceValues) v = 0;
}

void* D3D12Renderer::GetDevice() const { return m_device.Get(); }

void D3D12Renderer::GetCurrentRTV(void* outCpuHandle) const {
    const auto handle = CurrentRTV();
    memcpy(outCpuHandle, &handle, sizeof(D3D12_CPU_DESCRIPTOR_HANDLE));
}

void D3D12Renderer::GetOffscreenSRV(void* outCpuHandle, void* outGpuHandle) const {
    if (!IsLiveView(DEFAULT_VIEW) || !m_views[DEFAULT_VIEW].srvHeap) return;
    auto cpu = m_views[DEFAULT_VIEW].srvHeap->GetCPUDescriptorHandleForHeapStart();
    auto gpu = m_views[DEFAULT_VIEW].srvHeap->GetGPUDescriptorHandleForHeapStart();
    memcpy(outCpuHandle, &cpu, sizeof(D3D12_CPU_DESCRIPTOR_HANDLE));
    memcpy(outGpuHandle, &gpu, sizeof(D3D12_GPU_DESCRIPTOR_HANDLE));
}

void D3D12Renderer::CopyOffscreenSRVTo(void* outCpuHandle) const { CopyViewSRVTo(DEFAULT_VIEW, outCpuHandle); }

void D3D12Renderer::Shutdown() {
    if (!m_commandQueue) return;
    m_frameInFlight = false;
    FlushDeferredDestroys(); // destroys requested during the last frame

    WaitForGPU();

    // Every object created from the device must be released here, before the
    // device itself: anything left holds a reference that keeps the device —
    // and the event / thread handles the runtime and debug layer own for it —
    // alive past Shutdown. (Phase 22: the EngineHost soak found 2 handles kept
    // per Init/Shutdown; the debug pipeline, line buffers, upload list, texture
    // pool and texture heap were never released here.)

#ifdef _DEBUG
    // Kept until the very end to report what is still alive (Debug console)
    ComPtr<ID3D12DebugDevice> debugDevice;
    m_device.As(&debugDevice);
#endif

    // Unmap the persistently mapped buffers before releasing them
    if (m_timestampReadback && m_timestampData) {
        m_timestampReadback->Unmap(0, nullptr);
        m_timestampData = nullptr;
    }
    for (uint32_t i = 0; i < FRAME_COUNT; ++i) {
        if (m_debugLineBuffers[i] && m_debugLineMapped[i]) m_debugLineBuffers[i]->Unmap(0, nullptr);
        m_debugLineMapped[i] = nullptr;
        m_debugLineBuffers[i].Reset();

        if (m_debugTextBuffers[i] && m_debugTextMapped[i]) m_debugTextBuffers[i]->Unmap(0, nullptr);
        m_debugTextMapped[i] = nullptr;
        m_debugTextBuffers[i].Reset();

        m_constantRings[i].Detach();
        if (m_constantBuffers[i] && m_constantMapped[i]) m_constantBuffers[i]->Unmap(0, nullptr);
        m_constantMapped[i] = nullptr;
        m_constantBuffers[i].Reset();
    }
    m_frameConstantsAddress = 0;

    // Billboard pipeline and its mapped instance buffers (d3d12_renderer_billboards.cpp)
    ReleaseBillboardPipeline();

    // Meshes and textures (the white fallback and the font atlas included),
    // then the texture heap
    for (auto& mesh: m_meshes) mesh = {};
    for (auto& texture: m_textures) texture = {};
    m_whiteTexture      = INVALID_TEXTURE;
    m_flatNormalTexture = INVALID_TEXTURE;
    m_debugTextAtlas.Reset();
    m_debugFont = {};
    m_srvHeap.Reset();

    // Pipelines
    m_debugTextPSODepth.Reset();
    m_debugTextPSO.Reset();
    m_debugTextRootSig.Reset();
    m_tonemapPSO.Reset();
    m_tonemapRootSig.Reset();
    m_outlineEdgePSO.Reset();
    m_outlineEdgeRootSig.Reset();
    m_outlineMaskCoveredPSO.Reset();
    m_outlineMaskVisiblePSO.Reset();
    m_debugPSODepth.Reset();
    m_debugPSO.Reset();
    m_debugRootSig.Reset();
    m_depthOpaquePSO.Reset();
    m_depthMaskedPSO.Reset();
    m_meshEqualPSO.Reset();
    m_meshVS.Reset();
    m_meshPSO.Reset();
    m_meshMaskedPSO.Reset();
    m_rootSignature.Reset();

    // Timestamp queries
    m_timestampReadback.Reset();
    m_timestampHeap.Reset();

    // Every view (targets, descriptors, command lists)
    m_meshQueue.Clear();
    m_currentList = nullptr;
    m_currentView = INVALID_VIEW;
    m_presentView = INVALID_VIEW;
    for (auto& view: m_views) view = {};

    // Command lists and allocators
    m_uploadList.Reset();
    m_uploadAllocator.Reset();
    m_transitionList.Reset();
    for (auto& a: m_transitionAllocators) a.Reset();
    for (auto& list: m_stampLists) list.Reset();
    for (auto& perFrame: m_stampAllocators)
        for (auto& a: perFrame) a.Reset();
    m_commandList.Reset();
    for (auto& a: m_commandAllocators) a.Reset();
    for (auto& rt: m_renderTargets) rt.Reset();

    // Core objects last
    m_rtvHeap.Reset();
    m_fence.Reset();

    if (m_fenceEvent) {
        CloseHandle(m_fenceEvent);
        m_fenceEvent = nullptr;
    }

    m_swapChain.Reset();
    m_commandQueue.Reset();
    m_device.Reset();

#ifdef _DEBUG
    // Only the debug device itself should still hold the device now. Anything
    // else listed (CLion Debug console, not the Run tab) was not released.
    if (debugDevice) debugDevice->ReportLiveDeviceObjects(D3D12_RLDO_SUMMARY | D3D12_RLDO_IGNORE_INTERNAL);
#endif
}

bool D3D12Renderer::CreateDevice() {
#ifdef _DEBUG
    ComPtr<ID3D12Debug> debug;
    if (SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)))) debug->EnableDebugLayer();
#endif

    ComPtr<IDXGIFactory6> factory;
    if (FAILED(CreateDXGIFactory2(0, IID_PPV_ARGS(&factory)))) return false;

    ComPtr<IDXGIAdapter1> adapter;
    factory->EnumAdapterByGpuPreference(0, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(&adapter));

    if (FAILED(D3D12CreateDevice(adapter.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&m_device)))) return false;

    return true;
}

bool D3D12Renderer::CreateCommandQueue() {
    D3D12_COMMAND_QUEUE_DESC desc = {};
    desc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    desc.Flags = D3D12_COMMAND_QUEUE_FLAG_NONE;

    return SUCCEEDED(m_device->CreateCommandQueue(&desc, IID_PPV_ARGS(&m_commandQueue)));
}

bool D3D12Renderer::CreateSwapChain() {
    ComPtr<IDXGIFactory6> factory;
    if (FAILED(CreateDXGIFactory2(0, IID_PPV_ARGS(&factory)))) return false;

    DXGI_SWAP_CHAIN_DESC1 desc = {};
    desc.BufferCount = FRAME_COUNT;
    desc.Width = m_width;
    desc.Height = m_height;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    desc.SampleDesc = {1, 0};

    ComPtr<IDXGISwapChain1> swap_chain;
    if (FAILED(factory->CreateSwapChainForHwnd(
        m_commandQueue.Get(), m_hwnd, &desc, nullptr, nullptr, &swap_chain))) return false;

    if (FAILED(swap_chain.As(&m_swapChain))) return false;

    m_frameIndex = m_swapChain->GetCurrentBackBufferIndex();
    return true;
}

bool D3D12Renderer::CreateRTVHeap() {
    D3D12_DESCRIPTOR_HEAP_DESC desc = {};
    desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    desc.NumDescriptors = FRAME_COUNT;
    desc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;

    if (FAILED(m_device->CreateDescriptorHeap(&desc, IID_PPV_ARGS(&m_rtvHeap)))) return false;

    m_rtvDescriptorSize = m_device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);

    D3D12_CPU_DESCRIPTOR_HANDLE handle = m_rtvHeap->GetCPUDescriptorHandleForHeapStart();
    for (uint32_t i = 0; i < FRAME_COUNT; ++i) {
        if (FAILED(m_swapChain->GetBuffer(i, IID_PPV_ARGS(&m_renderTargets[i])))) return false;
        m_device->CreateRenderTargetView(m_renderTargets[i].Get(), nullptr, handle);
        handle.ptr += m_rtvDescriptorSize;
    }

    return true;
}

bool D3D12Renderer::CreateCommandAllocatorAndList() {
    if (!CreatePerFrameAllocators(m_commandAllocators, m_commandList, "main")) return false;
    if (!CreatePerFrameAllocators(m_transitionAllocators, m_transitionList, "transition")) return false;
    for (uint32_t i = 0; i < kStampLists; ++i)
        if (!CreatePerFrameAllocators(m_stampAllocators[i], m_stampLists[i], "timestamp")) return false;

    // ── Dedicated upload allocator ─────────────────────────────────────────
    if (FAILED(m_device->CreateCommandAllocator(
        D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&m_uploadAllocator)))) return false;
    if (FAILED(m_device->CreateCommandList(
        0, D3D12_COMMAND_LIST_TYPE_DIRECT, m_uploadAllocator.Get(), nullptr,
        IID_PPV_ARGS(&m_uploadList)))) return false;
    m_uploadList->Close();

    return true;
}

bool D3D12Renderer::CreateFence() {
    if (FAILED(m_device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&m_fence)))) return false;

    m_fenceValue = 1;
    for (uint64_t& v: m_frameFenceValues) v = 0;

    m_fenceEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    return m_fenceEvent != nullptr;
}

bool D3D12Renderer::CreateViewTargets(RenderView& view, const uint32_t width, const uint32_t height) const {
    // ── Texture ────────────────────────────────────────────────────────────
    D3D12_RESOURCE_DESC desc = {};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    desc.Width = width;
    desc.Height = height;
    desc.DepthOrArraySize = 1;
    desc.MipLevels = 1;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc = {1, 0};
    desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;

    D3D12_CLEAR_VALUE clear_value = {};
    clear_value.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    clear_value.Color[0] = 0.1f;
    clear_value.Color[1] = 0.1f;
    clear_value.Color[2] = 0.15f;
    clear_value.Color[3] = 1.0f;

    D3D12_HEAP_PROPERTIES heap_props = {};
    heap_props.Type = D3D12_HEAP_TYPE_DEFAULT;

    HRESULT hr = m_device->CreateCommittedResource(&heap_props, D3D12_HEAP_FLAG_NONE, &desc,
                                                   D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, &clear_value,
                                                   IID_PPV_ARGS(&view.target));

    if (FAILED(hr)) {
        printf("CreateViewTargets: CreateCommittedResource failed 0x%08lX for %ux%u\n", hr, width, height);
        // Reset dimensions so ResizeView's early-out doesn't block a future retry
        view.width  = 0;
        view.height = 0;
        return false;
    }

    // Only record the dimensions after the resource is confirmed alive
    view.width  = width;
    view.height = height;

    // ── RTV heap — for rendering into the texture ──────────────────────────
    D3D12_DESCRIPTOR_HEAP_DESC rtv_desc = {};
    rtv_desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    rtv_desc.NumDescriptors = 1;
    rtv_desc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
    if (FAILED(m_device->CreateDescriptorHeap(&rtv_desc, IID_PPV_ARGS(&view.rtvHeap)))) return false;

    m_device->CreateRenderTargetView(view.target.Get(), nullptr,
                                     view.rtvHeap->GetCPUDescriptorHandleForHeapStart());

    // ── SRV heap — CPU-readable staging heap, used as CopyDescriptorsSimple source.
    //    Must NOT be shader-visible: shader-visible heaps are CPU write-only,
    //    making them invalid as a copy source (error #654).
    //    The actual shader-visible descriptor lives in the shared srv_heap in main.cpp.
    D3D12_DESCRIPTOR_HEAP_DESC srv_desc = {};
    srv_desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    srv_desc.NumDescriptors = 1;
    srv_desc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE; // NOT shader-visible
    if (FAILED(m_device->CreateDescriptorHeap(&srv_desc, IID_PPV_ARGS(&view.srvHeap)))) return false;

    m_device->CreateShaderResourceView(view.target.Get(), nullptr,
                                       view.srvHeap->GetCPUDescriptorHandleForHeapStart());

    // ── HDR scene colour (same size) ───────────────────────────────────────
    // Starts in PIXEL_SHADER_RESOURCE like the display target: BeginView
    // moves both to RENDER_TARGET, the tonemap pass moves this one back
    D3D12_RESOURCE_DESC hdr_desc = desc;
    hdr_desc.Format = HDR_FORMAT;

    D3D12_CLEAR_VALUE hdr_clear = {};
    hdr_clear.Format = HDR_FORMAT;
    for (int c = 0; c < 4; ++c) hdr_clear.Color[c] = kHdrClearColor[c];

    hr = m_device->CreateCommittedResource(&heap_props, D3D12_HEAP_FLAG_NONE, &hdr_desc,
                                           D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, &hdr_clear,
                                           IID_PPV_ARGS(&view.hdr));
    if (FAILED(hr)) {
        printf("CreateViewTargets: HDR target creation failed 0x%08lX\n", hr);
        return false;
    }
    view.hdr->SetName(L"ViewHDR");

    D3D12_DESCRIPTOR_HEAP_DESC hdr_rtv_desc = {};
    hdr_rtv_desc.Type           = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    hdr_rtv_desc.NumDescriptors = 1;
    if (FAILED(m_device->CreateDescriptorHeap(&hdr_rtv_desc, IID_PPV_ARGS(&view.hdrRtvHeap)))) return false;
    m_device->CreateRenderTargetView(view.hdr.Get(), nullptr, view.hdrRtvHeap->GetCPUDescriptorHandleForHeapStart());

    // ── Depth buffer ───────────────────────────────────────────────────────
    D3D12_RESOURCE_DESC depth_desc = {};
    depth_desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    depth_desc.Width = width;
    depth_desc.Height = height;
    depth_desc.DepthOrArraySize = 1;
    depth_desc.MipLevels = 1;
    depth_desc.Format = DXGI_FORMAT_D32_FLOAT;
    depth_desc.SampleDesc = {1, 0};
    depth_desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;

    D3D12_CLEAR_VALUE depth_clear = {};
    depth_clear.Format = DXGI_FORMAT_D32_FLOAT;
    depth_clear.DepthStencil.Depth = 1.0f;

    hr = m_device->CreateCommittedResource(&heap_props, D3D12_HEAP_FLAG_NONE, &depth_desc,
                                           D3D12_RESOURCE_STATE_DEPTH_WRITE, &depth_clear,
                                           IID_PPV_ARGS(&view.depth));

    if (FAILED(hr)) {
        printf("CreateViewTargets: depth buffer creation failed 0x%08lX\n", hr);
        return false;
    }

    // DSV heap
    D3D12_DESCRIPTOR_HEAP_DESC dsv_desc = {};
    dsv_desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
    dsv_desc.NumDescriptors = 1;
    dsv_desc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
    if (FAILED(m_device->CreateDescriptorHeap(&dsv_desc, IID_PPV_ARGS(&view.dsvHeap)))) return false;

    D3D12_DEPTH_STENCIL_VIEW_DESC dsv_view = {};
    dsv_view.Format = DXGI_FORMAT_D32_FLOAT;
    dsv_view.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
    m_device->CreateDepthStencilView(view.depth.Get(), &dsv_view,
                                     view.dsvHeap->GetCPUDescriptorHandleForHeapStart());

    // ── Outline mask (R8G8, same size) ─────────────────────────────────────
    D3D12_RESOURCE_DESC mask_desc = desc;
    mask_desc.Format = DXGI_FORMAT_R8G8_UNORM;

    D3D12_CLEAR_VALUE mask_clear = {};
    mask_clear.Format = DXGI_FORMAT_R8G8_UNORM;

    hr = m_device->CreateCommittedResource(&heap_props, D3D12_HEAP_FLAG_NONE, &mask_desc,
                                           D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, &mask_clear,
                                           IID_PPV_ARGS(&view.mask));
    if (FAILED(hr)) {
        printf("CreateViewTargets: outline mask creation failed 0x%08lX\n", hr);
        return false;
    }

    D3D12_DESCRIPTOR_HEAP_DESC mask_rtv_desc = {};
    mask_rtv_desc.Type           = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    mask_rtv_desc.NumDescriptors = 1;
    if (FAILED(m_device->CreateDescriptorHeap(&mask_rtv_desc, IID_PPV_ARGS(&view.maskRtvHeap)))) return false;
    m_device->CreateRenderTargetView(view.mask.Get(), nullptr, view.maskRtvHeap->GetCPUDescriptorHandleForHeapStart());

    // SRVs in the shader-visible texture heap, fixed slots per view: the
    // outline mask and the HDR scene colour
    if (m_srvHeap) {
        const auto viewIndex = static_cast<uint32_t>(&view - m_views);
        const D3D12_CPU_DESCRIPTOR_HANDLE heapStart = m_srvHeap->GetCPUDescriptorHandleForHeapStart();

        D3D12_CPU_DESCRIPTOR_HANDLE maskSrv = heapStart;
        maskSrv.ptr += static_cast<SIZE_T>(OUTLINE_MASK_SLOT_BASE + viewIndex) * m_srvDescriptorSize;
        m_device->CreateShaderResourceView(view.mask.Get(), nullptr, maskSrv);

        D3D12_CPU_DESCRIPTOR_HANDLE hdrSrv = heapStart;
        hdrSrv.ptr += static_cast<SIZE_T>(HDR_SRV_SLOT_BASE + viewIndex) * m_srvDescriptorSize;
        m_device->CreateShaderResourceView(view.hdr.Get(), nullptr, hdrSrv);
    } else {
        // Views are created after the texture heap (Init); without it the
        // tonemap pass would sample an empty descriptor
        printf("CreateViewTargets: no texture heap yet - view SRVs not created\n");
        return false;
    }

    return true;
}

void D3D12Renderer::WaitForGPU() {
    // Hard full flush — used on resize/shutdown only, not per-frame
    const uint64_t value = m_fenceValue;
    m_commandQueue->Signal(m_fence.Get(), value);
    ++m_fenceValue;

    if (m_fence->GetCompletedValue() < value) {
        m_fence->SetEventOnCompletion(value, m_fenceEvent);
        WaitForSingleObject(m_fenceEvent, INFINITE);
    }

    m_frameIndex = m_swapChain->GetCurrentBackBufferIndex();
}

D3D12_CPU_DESCRIPTOR_HANDLE D3D12Renderer::CurrentRTV() const {
    D3D12_CPU_DESCRIPTOR_HANDLE handle = m_rtvHeap->GetCPUDescriptorHandleForHeapStart();
    handle.ptr += static_cast<SIZE_T>(m_frameIndex) * m_rtvDescriptorSize;
    return handle;
}

// ── New helpers ────────────────────────────────────────────────────────────

void D3D12Renderer::TransitionBarrier(ID3D12GraphicsCommandList* list, ID3D12Resource* resource,
                                      D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after) {
    D3D12_RESOURCE_BARRIER barrier = {};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource = resource;
    barrier.Transition.StateBefore = before;
    barrier.Transition.StateAfter = after;
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    list->ResourceBarrier(1, &barrier);
}

bool D3D12Renderer::CreatePerFrameAllocators(ComPtr<ID3D12CommandAllocator> outAllocators[FRAME_COUNT],
                                             ComPtr<ID3D12GraphicsCommandList>& outList, const char* debugName) const {
    for (uint32_t i = 0; i < FRAME_COUNT; ++i) {
        if (FAILED(m_device->CreateCommandAllocator(
            D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&outAllocators[i])))) {
            printf("Renderer: failed to create %s allocator %u\n", debugName, i);
            return false;
        }
    }

    if (FAILED(m_device->CreateCommandList(
        0, D3D12_COMMAND_LIST_TYPE_DIRECT, outAllocators[0].Get(), nullptr, IID_PPV_ARGS(&outList)))) {
        printf("Renderer: failed to create %s command list\n", debugName);
        return false;
    }

    outList->Close();
    return true;
}

bool D3D12Renderer::CreateTimestampQueryHeap() {
    // ── Query heap ─────────────────────────────────────────────────────────
    D3D12_QUERY_HEAP_DESC heap_desc = {};
    heap_desc.Type = D3D12_QUERY_HEAP_TYPE_TIMESTAMP;
    heap_desc.Count = TIMESTAMPS_PER_FRAME * FRAME_COUNT;

    if (FAILED(m_device->CreateQueryHeap(&heap_desc, IID_PPV_ARGS(&m_timestampHeap)))) {
        printf("Renderer: CreateQueryHeap failed\n");
        return false;
    }

    // ── Readback buffer ────────────────────────────────────────────────────
    // One uint64_t per timestamp slot, persistently mapped.
    const uint64_t buffer_size = sizeof(uint64_t) * TIMESTAMPS_PER_FRAME * FRAME_COUNT;

    D3D12_HEAP_PROPERTIES heap_props = {};
    heap_props.Type = D3D12_HEAP_TYPE_READBACK;

    D3D12_RESOURCE_DESC res_desc = {};
    res_desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    res_desc.Width = buffer_size;
    res_desc.Height = 1;
    res_desc.DepthOrArraySize = 1;
    res_desc.MipLevels = 1;
    res_desc.SampleDesc = {1, 0};
    res_desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

    if (FAILED(m_device->CreateCommittedResource(
        &heap_props, D3D12_HEAP_FLAG_NONE, &res_desc, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&
            m_timestampReadback)))) {
        printf("Renderer: timestamp readback buffer creation failed\n");
        return false;
    }

    // Persistent map — READBACK heaps are always CPU-readable, no range needed
    D3D12_RANGE read_range = {0, buffer_size};
    if (FAILED(m_timestampReadback->Map(0, &read_range, reinterpret_cast<void**>(&m_timestampData)))) {
        printf("Renderer: timestamp readback map failed\n");
        return false;
    }

    // ── GPU timestamp frequency ────────────────────────────────────────────
    if (FAILED(m_commandQueue->GetTimestampFrequency(&m_gpuTimestampFreq))) {
        printf("Renderer: GetTimestampFrequency failed\n");
        return false;
    }

    printf("Renderer: GPU timestamp frequency = %llu Hz\n", m_gpuTimestampFreq);
    return true;
}

// ── Constant buffers ───────────────────────────────────────────────────────

bool D3D12Renderer::CreateConstantBuffers() {
    // One UPLOAD buffer per frame in flight, mapped for the renderer's
    // lifetime (UPLOAD heaps may stay mapped; the CPU only ever writes them).
    // The GPU reads the constants straight from here, like the debug line
    // buffers. Buffers are 64 KB aligned, so the 256-byte CBV rule holds for
    // every offset the ring hands out.
    D3D12_HEAP_PROPERTIES upload_heap = {};
    upload_heap.Type = D3D12_HEAP_TYPE_UPLOAD;

    D3D12_RESOURCE_DESC desc = {};
    desc.Dimension        = D3D12_RESOURCE_DIMENSION_BUFFER;
    desc.Width            = CONSTANT_RING_BYTES_PER_FRAME;
    desc.Height           = 1;
    desc.DepthOrArraySize = 1;
    desc.MipLevels        = 1;
    desc.SampleDesc       = {1, 0};
    desc.Layout           = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

    for (uint32_t i = 0; i < FRAME_COUNT; ++i) {
        if (FAILED(m_device->CreateCommittedResource(&upload_heap, D3D12_HEAP_FLAG_NONE, &desc,
                                                     D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                                     IID_PPV_ARGS(&m_constantBuffers[i])))) {
            printf("Renderer: constant buffer creation failed\n");
            return false;
        }
        m_constantBuffers[i]->SetName(i == 0 ? L"ConstantRing0" : L"ConstantRing1");

        const D3D12_RANGE read_range = {0, 0}; // CPU never reads it back
        if (FAILED(m_constantBuffers[i]->Map(0, &read_range, &m_constantMapped[i]))) {
            printf("Renderer: constant buffer map failed\n");
            return false;
        }
        if (!m_constantRings[i].Attach(m_constantMapped[i], m_constantBuffers[i]->GetGPUVirtualAddress(),
                                       CONSTANT_RING_BYTES_PER_FRAME)) {
            printf("Renderer: constant ring attach failed (GPU address not 256-byte aligned?)\n");
            return false;
        }
    }

    printf("Renderer: constant ring ready (%llu KB per frame)\n",
           static_cast<unsigned long long>(CONSTANT_RING_BYTES_PER_FRAME / 1024));
    return true;
}

void D3D12Renderer::ReportConstantOverflow() {
    if (m_constantOverflowWarned) return;
    m_constantOverflowWarned = true;
    printf("Renderer: constant ring full (%llu KB this frame) - remaining draws skipped\n",
           static_cast<unsigned long long>(CONSTANT_RING_BYTES_PER_FRAME / 1024));
}

bool D3D12Renderer::EnsureFrameConstants() {
    if (!m_currentList) return false;
    if (m_frameConstantsAddress != 0) return true;

    nox::render::FrameConstants frame = nox::render::MakeFrameConstants(m_viewMatrix, m_projMatrix);
    nox::render::ApplyLighting(frame, m_lighting);
    frame.viewMode = static_cast<uint32_t>(m_viewMode);

    // The point lights first: culling them against this view sets the count
    // the frame constants carry. Never an empty allocation, so t1 always
    // points at valid memory even with no lights (the shader reads none).
    nox::render::GpuPointLight lights[nox::render::kMaxPointLightsPerView];
    const uint32_t lightCount = nox::render::BuildPointLights(frame, m_lighting, lights);
    const uint64_t lightBytes = sizeof(nox::render::GpuPointLight) * (lightCount > 0 ? lightCount : 1);

    nox::render::UploadRing&           ring        = m_constantRings[m_frameIndex];
    const nox::render::RingAllocation  lightsAlloc = ring.Allocate(lightBytes);
    const nox::render::RingAllocation  frameAlloc  = ring.Push(frame);
    if (!lightsAlloc.IsValid() || !frameAlloc.IsValid()) {
        ReportConstantOverflow();
        return false;
    }
    if (lightCount > 0) std::memcpy(lightsAlloc.cpu, lights, sizeof(nox::render::GpuPointLight) * lightCount);
    else std::memset(lightsAlloc.cpu, 0, lightBytes);

    m_pointLightsAddress    = lightsAlloc.gpu;
    m_frameConstantsAddress = frameAlloc.gpu;
    return true;
}

D3D12_GPU_VIRTUAL_ADDRESS D3D12Renderer::PushDrawConstants(const mat4& worldMatrix, const Material& material) {
    const nox::render::RingAllocation a =
        m_constantRings[m_frameIndex].Push(nox::render::MakeDrawConstants(worldMatrix, material));
    if (!a.IsValid()) {
        ReportConstantOverflow();
        return 0;
    }
    return a.gpu;
}

bool D3D12Renderer::CreateMeshPipeline() {
    // ── Root signature ─────────────────────────────────────────────────────
    // Slot 0: root CBV b0 — FrameConstants (camera), vertex + pixel
    // Slot 1: descriptor table — t0, base colour texture, pixel-only
    // Slot 2: root CBV b1 — DrawConstants (world, normal matrix, material factors), vertex + pixel
    // Slot 3: root SRV t5 — the view's point lights (StructuredBuffer), pixel-only
    // Slots 4-7: descriptor tables — t1 metallic-roughness, t2 normal, t3
    //            occlusion, t4 emissive, pixel-only
    // Each texture table points at that texture's own SRV in the texture
    // heap: no per-draw descriptor copies. Total DWORD cost: 2 + 1 + 2 + 2 +
    // 4 = 11 (limit: 64). Root CBVs point straight into the upload ring, so no
    // descriptors are needed for constants. The slot numbers predate PBR
    // step 3 (0-3), so the new tables go after them.
    D3D12_ROOT_PARAMETER root_params[kMeshRootParams] = {};

    root_params[kMeshSlotFrame].ParameterType             = D3D12_ROOT_PARAMETER_TYPE_CBV;
    root_params[kMeshSlotFrame].Descriptor.ShaderRegister = 0; // b0
    root_params[kMeshSlotFrame].Descriptor.RegisterSpace  = 0;
    root_params[kMeshSlotFrame].ShaderVisibility          = D3D12_SHADER_VISIBILITY_ALL;

    // One single-SRV range per texture slot: t0-t4
    D3D12_DESCRIPTOR_RANGE srv_ranges[5] = {};
    for (UINT i = 0; i < 5; ++i) {
        srv_ranges[i].RangeType                         = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
        srv_ranges[i].NumDescriptors                    = 1;
        srv_ranges[i].BaseShaderRegister                = i;
        srv_ranges[i].RegisterSpace                     = 0;
        srv_ranges[i].OffsetInDescriptorsFromTableStart = 0;
    }
    const UINT textureSlots[5] = {kMeshSlotTexture, kMeshSlotMetalRough, kMeshSlotNormal, kMeshSlotOcclusion,
                                  kMeshSlotEmissive};
    for (UINT i = 0; i < 5; ++i) {
        D3D12_ROOT_PARAMETER& param               = root_params[textureSlots[i]];
        param.ParameterType                       = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        param.DescriptorTable.NumDescriptorRanges = 1;
        param.DescriptorTable.pDescriptorRanges   = &srv_ranges[i];
        param.ShaderVisibility                    = D3D12_SHADER_VISIBILITY_PIXEL;
    }

    root_params[kMeshSlotDraw].ParameterType             = D3D12_ROOT_PARAMETER_TYPE_CBV;
    root_params[kMeshSlotDraw].Descriptor.ShaderRegister = 1; // b1
    root_params[kMeshSlotDraw].Descriptor.RegisterSpace  = 0;
    root_params[kMeshSlotDraw].ShaderVisibility          = D3D12_SHADER_VISIBILITY_ALL;

    // A root SRV, like the CBVs: points straight into the upload ring (a
    // StructuredBuffer needs no descriptor this way). t5: t0-t4 are the
    // material's textures
    root_params[kMeshSlotLights].ParameterType             = D3D12_ROOT_PARAMETER_TYPE_SRV;
    root_params[kMeshSlotLights].Descriptor.ShaderRegister = 5; // t5
    root_params[kMeshSlotLights].Descriptor.RegisterSpace  = 0;
    root_params[kMeshSlotLights].ShaderVisibility          = D3D12_SHADER_VISIBILITY_PIXEL;

    // Static sampler — anisotropic wrap at s0: sharp textures at grazing
    // angles now that every texture has mips (PBR step 1)
    D3D12_STATIC_SAMPLER_DESC sampler = {};
    sampler.Filter           = D3D12_FILTER_ANISOTROPIC;
    sampler.AddressU         = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
    sampler.AddressV         = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
    sampler.AddressW         = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
    sampler.MipLODBias       = 0.f;
    sampler.MaxAnisotropy    = 8;
    sampler.ComparisonFunc   = D3D12_COMPARISON_FUNC_ALWAYS;
    sampler.MinLOD           = 0.f;
    sampler.MaxLOD           = D3D12_FLOAT32_MAX;
    sampler.ShaderRegister   = 0; // s0
    sampler.RegisterSpace    = 0;
    sampler.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

    D3D12_ROOT_SIGNATURE_DESC rs_desc = {};
    rs_desc.NumParameters     = _countof(root_params);
    rs_desc.pParameters       = root_params;
    rs_desc.NumStaticSamplers = 1;
    rs_desc.pStaticSamplers   = &sampler;
    rs_desc.Flags             = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;

    ComPtr<ID3DBlob> rs_blob, rs_error;
    if (FAILED(D3D12SerializeRootSignature(&rs_desc, D3D_ROOT_SIGNATURE_VERSION_1, &rs_blob, &rs_error))) {
        if (rs_error) printf("Renderer: RS serialise error: %s\n", static_cast<char*>(rs_error->GetBufferPointer()));
        return false;
    }

    if (FAILED(m_device->CreateRootSignature(0, rs_blob->GetBufferPointer(),
        rs_blob->GetBufferSize(), IID_PPV_ARGS(&m_rootSignature)))) {
        printf("Renderer: CreateRootSignature failed\n");
        return false;
    }

    // ── Compile shaders from file ──────────────────────────────────────────
    // mesh_shader.hlsl lives next to the renderer DLL in the bin directory,
    // and is looked up there by absolute path (not via the working directory).
    // Compiled at runtime, so the shader can be edited without rebuilding the
    // DLL. Its #include "color_common.hlsl" resolves next to the DLL too
    // (CMake copies every .hlsl there); CompileShaderFile strips any BOM.
    ComPtr<ID3DBlob> vs_blob, ps_blob, err_blob;

    if (FAILED(CompileShaderFile(L"mesh_shader.hlsl", "VSMain", "vs_5_0", &vs_blob, &err_blob))) {
        if (err_blob) printf("Renderer: VS compile error: %s\n", static_cast<char*>(err_blob->GetBufferPointer()));
        else printf("Renderer: %ls not found\n", PathNextToRenderer(L"mesh_shader.hlsl").c_str());
        return false;
    }
    if (FAILED(CompileShaderFile(L"mesh_shader.hlsl", "PSMain", "ps_5_0", &ps_blob, &err_blob))) {
        if (err_blob) printf("Renderer: PS compile error: %s\n", static_cast<char*>(err_blob->GetBufferPointer()));
        return false;
    }

    // ── Input layout matching Vertex struct ────────────────────────────────
    // position(12) + normal(12) + uv(8) + colour(4) + tangent(16) = 52 bytes.
    // An element the vertex shader doesn't read is allowed: TANGENT is used
    // from PBR step 4 (normal mapping) on
    static_assert(sizeof(Vertex) == 52, "the input layouts below must match Vertex");
    D3D12_INPUT_ELEMENT_DESC input_layout[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0,  0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"NORMAL",   0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT,    0, 24, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"COLOR",    0, DXGI_FORMAT_R8G8B8A8_UNORM,  0, 32, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"TANGENT",  0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 36, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
    };

    // ── Pipeline state object ──────────────────────────────────────────────
    D3D12_GRAPHICS_PIPELINE_STATE_DESC pso_desc = {};
    pso_desc.pRootSignature = m_rootSignature.Get();
    pso_desc.VS = {vs_blob->GetBufferPointer(), vs_blob->GetBufferSize()};
    pso_desc.PS = {ps_blob->GetBufferPointer(), ps_blob->GetBufferSize()};
    pso_desc.InputLayout = {input_layout, _countof(input_layout)};
    m_meshVS = vs_blob; // the outline mask PSOs reuse it
    pso_desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    pso_desc.NumRenderTargets = 1;
    pso_desc.RTVFormats[0] = HDR_FORMAT; // linear scene colour; the tonemap pass makes it displayable
    pso_desc.DSVFormat = DXGI_FORMAT_D32_FLOAT;
    pso_desc.SampleMask = UINT_MAX;
    pso_desc.SampleDesc = {1, 0};

    // Default rasterizer
    pso_desc.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    pso_desc.RasterizerState.CullMode = D3D12_CULL_MODE_BACK;
    pso_desc.RasterizerState.FrontCounterClockwise = TRUE;
    pso_desc.RasterizerState.DepthClipEnable = TRUE;

    // Default blend — opaque
    pso_desc.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;

    // Depth test — standard less-equal, write enabled
    pso_desc.DepthStencilState.DepthEnable = TRUE;
    pso_desc.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
    pso_desc.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;

    if (FAILED(m_device->CreateGraphicsPipelineState(&pso_desc, IID_PPV_ARGS(&m_meshPSO)))) {
        printf("Renderer: CreateGraphicsPipelineState failed\n");
        return false;
    }

    // ── Masked pipeline (PBR step 7): the same state, PSMain with the alpha
    // test. Only Mask materials use it, so opaque draws keep early depth
    // testing. Without it, Mask materials draw as opaque (logged here)
    {
        const D3D_SHADER_MACRO maskDefines[] = {{"NOX_ALPHA_MASK", "1"}, {nullptr, nullptr}};
        ComPtr<ID3DBlob>       masked_ps, masked_err;
        if (FAILED(CompileShaderFile(L"mesh_shader.hlsl", "PSMain", "ps_5_0", &masked_ps, &masked_err, maskDefines))) {
            printf("Renderer: masked PS compile error: %s - Mask materials draw as opaque\n",
                   masked_err ? static_cast<char*>(masked_err->GetBufferPointer()) : "file not found");
        } else {
            pso_desc.PS = {masked_ps->GetBufferPointer(), masked_ps->GetBufferSize()};
            if (FAILED(m_device->CreateGraphicsPipelineState(&pso_desc, IID_PPV_ARGS(&m_meshMaskedPSO))))
                printf("Renderer: masked mesh pipeline failed - Mask materials draw as opaque\n");
        }
    }

    printf("Renderer: mesh pipeline ready\n");
    return true;
}

bool D3D12Renderer::CreateDepthPrepassPipelines() {
    if (!m_meshVS || !m_rootSignature) return false;

    // The mesh pipeline's state, VS bytecode and input layout: bit-identical
    // depth in both passes is what makes EQUAL exact
    D3D12_INPUT_ELEMENT_DESC input_layout[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0,  0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"NORMAL",   0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT,    0, 24, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"COLOR",    0, DXGI_FORMAT_R8G8B8A8_UNORM,  0, 32, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"TANGENT",  0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 36, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
    };

    D3D12_GRAPHICS_PIPELINE_STATE_DESC pso = {};
    pso.pRootSignature        = m_rootSignature.Get();
    pso.VS                    = {m_meshVS->GetBufferPointer(), m_meshVS->GetBufferSize()};
    pso.InputLayout           = {input_layout, _countof(input_layout)};
    pso.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    pso.DSVFormat             = DXGI_FORMAT_D32_FLOAT;
    pso.SampleMask            = UINT_MAX;
    pso.SampleDesc            = {1, 0};
    pso.RasterizerState.FillMode              = D3D12_FILL_MODE_SOLID;
    pso.RasterizerState.CullMode              = D3D12_CULL_MODE_BACK; // same as the mesh pass
    pso.RasterizerState.FrontCounterClockwise = TRUE;
    pso.RasterizerState.DepthClipEnable       = TRUE;
    pso.DepthStencilState.DepthEnable    = TRUE;
    pso.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
    pso.DepthStencilState.DepthFunc      = D3D12_COMPARISON_FUNC_LESS_EQUAL;

    // ── Depth opaque: no pixel shader, no colour target ────────────────────
    pso.NumRenderTargets = 0;
    pso.RTVFormats[0]    = DXGI_FORMAT_UNKNOWN;
    if (FAILED(m_device->CreateGraphicsPipelineState(&pso, IID_PPV_ARGS(&m_depthOpaquePSO)))) {
        printf("Renderer: depth prepass opaque PSO failed\n");
        return false;
    }

    // ── Depth masked: PSDepthMask clips the cut-out pixels ─────────────────
    ComPtr<ID3DBlob> mask_ps, err;
    if (FAILED(CompileShaderFile(L"mesh_shader.hlsl", "PSDepthMask", "ps_5_0", &mask_ps, &err))) {
        printf("Renderer: PSDepthMask compile error: %s\n",
               err ? static_cast<char*>(err->GetBufferPointer()) : "file not found");
        m_depthOpaquePSO.Reset();
        return false;
    }
    pso.PS = {mask_ps->GetBufferPointer(), mask_ps->GetBufferSize()};
    if (FAILED(m_device->CreateGraphicsPipelineState(&pso, IID_PPV_ARGS(&m_depthMaskedPSO)))) {
        printf("Renderer: depth prepass masked PSO failed\n");
        m_depthOpaquePSO.Reset();
        return false;
    }

    // ── Shading after the prepass: PSMain without the clip, EQUAL, no write ─
    // A Mask material's cut-out pixels wrote no depth, so they fail EQUAL:
    // no clip needed, and the GPU keeps early depth testing for every draw
    ComPtr<ID3DBlob> ps;
    if (FAILED(CompileShaderFile(L"mesh_shader.hlsl", "PSMain", "ps_5_0", &ps, &err))) {
        printf("Renderer: prepass shading PS compile error: %s\n",
               err ? static_cast<char*>(err->GetBufferPointer()) : "file not found");
        m_depthOpaquePSO.Reset();
        m_depthMaskedPSO.Reset();
        return false;
    }
    pso.PS                               = {ps->GetBufferPointer(), ps->GetBufferSize()};
    pso.NumRenderTargets                 = 1;
    pso.RTVFormats[0]                    = HDR_FORMAT;
    pso.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
    pso.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
    pso.DepthStencilState.DepthFunc      = D3D12_COMPARISON_FUNC_EQUAL;
    if (FAILED(m_device->CreateGraphicsPipelineState(&pso, IID_PPV_ARGS(&m_meshEqualPSO)))) {
        printf("Renderer: prepass shading PSO failed\n");
        m_depthOpaquePSO.Reset();
        m_depthMaskedPSO.Reset();
        return false;
    }

    printf("Renderer: depth prepass ready\n");
    return true;
}

ComPtr<ID3D12Resource> D3D12Renderer::UploadToGPU(const void* data, uint64_t byteSize,
                                                  D3D12_RESOURCE_STATES finalState) {
    // ── Create destination resource (DEFAULT heap) ─────────────────────────
    D3D12_HEAP_PROPERTIES default_heap = {};
    default_heap.Type = D3D12_HEAP_TYPE_DEFAULT;

    D3D12_RESOURCE_DESC buf_desc = {};
    buf_desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    buf_desc.Width = byteSize;
    buf_desc.Height = 1;
    buf_desc.DepthOrArraySize = 1;
    buf_desc.MipLevels = 1;
    buf_desc.SampleDesc = {1, 0};
    buf_desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

    ComPtr<ID3D12Resource> dest;
    if (FAILED(m_device->CreateCommittedResource(
        &default_heap, D3D12_HEAP_FLAG_NONE, &buf_desc, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&dest)
    ))) { return nullptr; }

    // ── Create upload resource (UPLOAD heap) ───────────────────────────────
    D3D12_HEAP_PROPERTIES upload_heap = {};
    upload_heap.Type = D3D12_HEAP_TYPE_UPLOAD;

    ComPtr<ID3D12Resource> upload;
    if (FAILED(m_device->CreateCommittedResource(
        &upload_heap, D3D12_HEAP_FLAG_NONE, &buf_desc, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&upload)
    ))) { return nullptr; }

    // ── Copy CPU data into upload heap ─────────────────────────────────────
    void* mapped = nullptr;
    D3D12_RANGE read_range = {0, 0};
    upload->Map(0, &read_range, &mapped);
    memcpy(mapped, data, byteSize);
    upload->Unmap(0, nullptr);

    // ── Record copy command and flush synchronously ────────────────────────
    // Use the dedicated upload allocator — never touches per-frame allocators.
    m_uploadAllocator->Reset();
    m_uploadList->Reset(m_uploadAllocator.Get(), nullptr);

    m_uploadList->CopyResource(dest.Get(), upload.Get());

    TransitionBarrier(m_uploadList.Get(), dest.Get(), D3D12_RESOURCE_STATE_COPY_DEST, finalState);

    m_uploadList->Close();

    ID3D12CommandList* lists[] = {m_uploadList.Get()};
    m_commandQueue->ExecuteCommandLists(1, lists);
    WaitForGPU();

    // upload goes out of scope and is released — dest stays alive (returned)
    return dest;
}

MeshHandle D3D12Renderer::UploadMesh(const Vertex* vertices, uint32_t vertexCount, const uint32_t* indices,
                                     uint32_t indexCount) {
    if (!vertices || vertexCount == 0 || !indices || indexCount == 0) return INVALID_MESH;

    // Find a free slot
    uint32_t slot = INVALID_MESH;
    for (uint32_t i = 0; i < MAX_MESHES; ++i) {
        if (!m_meshes[i].alive) {
            slot = i;
            break;
        }
    }
    if (slot == INVALID_MESH) {
        printf("Renderer: UploadMesh — mesh pool full (%u slots)\n", MAX_MESHES);
        return INVALID_MESH;
    }

    GPUMesh& mesh = m_meshes[slot];

    // ── Upload vertex buffer ───────────────────────────────────────────────
    const uint64_t vb_size = sizeof(Vertex) * vertexCount;
    mesh.vertexBuffer = UploadToGPU(vertices, vb_size, D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER);
    if (!mesh.vertexBuffer) {
        printf("Renderer: VB upload failed\n");
        return INVALID_MESH;
    }

    mesh.vbv.BufferLocation = mesh.vertexBuffer->GetGPUVirtualAddress();
    mesh.vbv.SizeInBytes = static_cast<UINT>(vb_size);
    mesh.vbv.StrideInBytes = sizeof(Vertex);

    // ── Upload index buffer ────────────────────────────────────────────────
    const uint64_t ib_size = sizeof(uint32_t) * indexCount;
    mesh.indexBuffer = UploadToGPU(indices, ib_size, D3D12_RESOURCE_STATE_INDEX_BUFFER);
    if (!mesh.indexBuffer) {
        printf("Renderer: IB upload failed\n");
        mesh = {}; // release the already-uploaded vertex buffer — prevents a GPU resource leak
        return INVALID_MESH;
    }

    mesh.ibv.BufferLocation = mesh.indexBuffer->GetGPUVirtualAddress();
    mesh.ibv.SizeInBytes = static_cast<UINT>(ib_size);
    mesh.ibv.Format = DXGI_FORMAT_R32_UINT;

    mesh.indexCount = indexCount;

    // Object-space bounds, for picking — computed here because this is the
    // one place every mesh's vertices pass through (loads and hot reloads)
    mesh.boundsMin = {vertices[0].position[0], vertices[0].position[1], vertices[0].position[2]};
    mesh.boundsMax = mesh.boundsMin;
    for (uint32_t v = 1; v < vertexCount; ++v) {
        const float* p = vertices[v].position;
        if (p[0] < mesh.boundsMin.x) mesh.boundsMin.x = p[0];
        if (p[1] < mesh.boundsMin.y) mesh.boundsMin.y = p[1];
        if (p[2] < mesh.boundsMin.z) mesh.boundsMin.z = p[2];
        if (p[0] > mesh.boundsMax.x) mesh.boundsMax.x = p[0];
        if (p[1] > mesh.boundsMax.y) mesh.boundsMax.y = p[1];
        if (p[2] > mesh.boundsMax.z) mesh.boundsMax.z = p[2];
    }

    mesh.alive = true;

    printf("Renderer: UploadMesh slot=%u verts=%u indices=%u\n", slot, vertexCount, indexCount);
    return slot;
}

void D3D12Renderer::DestroyMesh(MeshHandle mesh) {
    if (mesh == INVALID_MESH || mesh >= MAX_MESHES || !m_meshes[mesh].alive) return;

    if (m_frameInFlight) {
        // Recorded lists may still draw it: free it at the end of EndFrame
        if (!m_meshes[mesh].pendingDestroy) {
            m_meshes[mesh].pendingDestroy = true;
            m_deferredMeshDestroys.push_back(mesh);
        }
        return;
    }

    WaitForGPU();
    m_meshes[mesh] = {}; // releases ComPtrs and resets alive=false
}

bool D3D12Renderer::GetMeshBounds(const MeshHandle mesh, vec3* outMin, vec3* outMax) const {
    if (mesh == INVALID_MESH || mesh >= MAX_MESHES || !m_meshes[mesh].alive) return false;
    if (outMin) *outMin = m_meshes[mesh].boundsMin;
    if (outMax) *outMax = m_meshes[mesh].boundsMax;
    return true;
}

void D3D12Renderer::SetCamera(const mat4& view, const mat4& proj) {
    m_viewMatrix = view;
    m_projMatrix = proj;
    m_culler.SetViewProj(Math::MatMul(view, proj)); // the frustum DrawMesh culls against
    // A new camera means new FrameConstants for the draws that follow
    m_frameConstantsAddress = 0;
}

void D3D12Renderer::SetLighting(const SceneLighting& lighting) {
    // Copied: the caller's point-light array only lives for the call
    m_pointLights.assign(lighting.pointLights,
                         lighting.pointLights ? lighting.pointLights + lighting.pointLightCount : lighting.pointLights);
    m_lighting                 = lighting;
    m_lighting.pointLights     = m_pointLights.empty() ? nullptr : m_pointLights.data();
    m_lighting.pointLightCount = static_cast<uint32_t>(m_pointLights.size());

    // Exposure drives this view's tonemap (clamped like nox.Environment's
    // field; NaN falls back to 0 EV)
    const float ev = lighting.exposure;
    m_exposureEV   = !(ev == ev) ? 0.f : (ev < -16.f ? -16.f : (ev > 16.f ? 16.f : ev));

    // New lighting means new FrameConstants for the draws that follow
    m_frameConstantsAddress = 0;
}

void D3D12Renderer::MarkPass(const uint32_t pass) {
    if (!m_currentList || !m_timestampHeap || pass == m_currentPass) return;
    uint32_t& used = m_passMarkCount[m_frameIndex];
    // Full: this view keeps timing into its current pass (the end mark always fits)
    if (!nox::render::PassMarkFits(used, pass)) return;

    const uint32_t query = m_frameIndex * TIMESTAMPS_PER_FRAME + FRAME_TIMESTAMPS + used;
    m_currentList->EndQuery(m_timestampHeap.Get(), D3D12_QUERY_TYPE_TIMESTAMP, query);
    m_passMarks[m_frameIndex][used++] = pass;
    m_currentPass                     = pass;
}

bool D3D12Renderer::GetPassTimings(PassTimings* out) const {
    if (!out) return false;
    *out = m_passTimings.Average();
    return out->frames > 0;
}

void D3D12Renderer::SetViewMode(const ViewMode mode) {
    if (!m_currentList || static_cast<uint32_t>(mode) >= kViewModeCount) return;
    if (mode == m_viewMode) return;
    m_viewMode = mode;
    // The mode is in FrameConstants: the draws that follow get new ones
    m_frameConstantsAddress = 0;
}

void D3D12Renderer::DrawMesh(MeshHandle mesh, const mat4& worldMatrix, const Material& material,
                             const MeshRange range) {
    if (mesh == INVALID_MESH || mesh >= MAX_MESHES || !m_meshes[mesh].alive || m_meshes[mesh].pendingDestroy) return;
    if (!m_rootSignature || !m_meshPSO || !m_currentList) return; // outside BeginView/EndView

    // The scene phase is over once an overlay was drawn: the HDR target has
    // already been tonemapped, so a mesh drawn now would never be seen
    if (m_viewTonemapped) {
        if (!m_lateMeshWarned) {
            printf("Renderer: DrawMesh after an overlay in view %u - dropped (draw meshes before "
                   "DrawOutline / DrawDebugLines / DrawDebugText)\n", m_currentView);
            m_lateMeshWarned = true;
        }
        return;
    }

    const GPUMesh& gm = m_meshes[mesh];

    // The submesh to draw (glTF import step 3): the whole mesh by default; a
    // range past the last index draws nothing (checked without overflow)
    const uint32_t firstIndex = range.indexCount == 0 ? 0 : range.firstIndex;
    const uint32_t indexCount = range.indexCount == 0 ? gm.indexCount : range.indexCount;
    if (firstIndex > gm.indexCount || indexCount > gm.indexCount - firstIndex) return;

    // Frustum culling: outside the camera, nothing is written or recorded
    if (!m_culler.ShouldDraw(gm.boundsMin, gm.boundsMax, worldMatrix)) return;

    if (!EnsureFrameConstants()) return; // ring full (logged)

    const D3D12_GPU_VIRTUAL_ADDRESS drawConstants = PushDrawConstants(worldMatrix, material);
    if (drawConstants == 0) return; // ring full (logged)

    // Recorded when the scene phase ends (RecordMeshQueue), with the frame
    // constants this draw saw: a later SetCamera / SetViewMode doesn't change it
    nox::render::MeshDrawItem item;
    item.mesh           = mesh;
    item.firstIndex     = firstIndex;
    item.indexCount     = indexCount;
    item.frameConstants = m_frameConstantsAddress;
    item.pointLights    = m_pointLightsAddress;
    item.drawConstants  = drawConstants;
    item.material       = material;
    m_meshQueue.Push(item);
}

void D3D12Renderer::RecordMeshQueue() {
    if (!m_currentList || m_meshQueue.Empty()) {
        m_meshQueue.Clear();
        return;
    }
    ID3D12GraphicsCommandList* list = m_currentList;

    // State every draw shares, set once for both passes
    list->SetGraphicsRootSignature(m_rootSignature.Get());
    ID3D12DescriptorHeap* heaps[] = {m_srvHeap.Get()};
    list->SetDescriptorHeaps(1, heaps);
    list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

    // With the prepass: depth first (every visible pixel's depth is known),
    // then shading with EQUAL, so each pixel runs the light loop once
    // The depth pass binds no colour target (its PSOs have none), then the
    // HDR target goes back for shading, as BeginView left it
    const bool prepass = DepthPrepassActive();
    if (prepass) {
        const RenderView&                 v      = m_views[m_currentView];
        const D3D12_CPU_DESCRIPTOR_HANDLE hdrRtv = v.hdrRtvHeap->GetCPUDescriptorHandleForHeapStart();
        const D3D12_CPU_DESCRIPTOR_HANDLE dsv    = v.dsvHeap->GetCPUDescriptorHandleForHeapStart();
        list->OMSetRenderTargets(0, nullptr, FALSE, &dsv);
        MarkPass(RenderPass::DepthPrepass);
        RecordMeshPass(true, true);
        MarkPass(RenderPass::Shading);
        list->OMSetRenderTargets(1, &hdrRtv, FALSE, &dsv);
    }
    RecordMeshPass(false, prepass);

    m_meshQueue.Clear();
}

void D3D12Renderer::RecordMeshPass(const bool depthOnly, const bool prepass) {
    ID3D12GraphicsCommandList* list = m_currentList;

    // Only what changes between draws is set again; root bindings survive a
    // PSO change (same root signature), so this pass starts from nothing bound
    ID3D12PipelineState*      boundPso    = nullptr;
    D3D12_GPU_VIRTUAL_ADDRESS boundFrame  = 0;
    D3D12_GPU_VIRTUAL_ADDRESS boundLights = 0;
    MeshHandle                boundMesh   = INVALID_MESH;

    const nox::render::MeshDrawItem* items = m_meshQueue.Items();
    for (uint32_t i = 0; i < m_meshQueue.Count(); ++i) {
        const nox::render::MeshDrawItem& item = items[i];
        // Still alive: a mesh destroyed mid-frame stays alive until EndFrame
        // (pendingDestroy), so a draw queued before that still draws, as before
        if (item.mesh >= MAX_MESHES || !m_meshes[item.mesh].alive) continue;
        const GPUMesh& gm = m_meshes[item.mesh];

        ID3D12PipelineState* pso = nullptr;
        if (depthOnly) {
            pso = nox::render::DepthPipelineFor(item.material.alphaMode) == nox::render::DepthPipeline::Masked
                      ? m_depthMaskedPSO.Get()
                      : m_depthOpaquePSO.Get();
        } else {
            switch (nox::render::ShadingPipelineFor(item.material.alphaMode, prepass)) {
                case nox::render::ShadingPipeline::Equal:  pso = m_meshEqualPSO.Get(); break;
                case nox::render::ShadingPipeline::Masked: pso = m_meshMaskedPSO ? m_meshMaskedPSO.Get() : m_meshPSO.Get(); break;
                default:                                   pso = m_meshPSO.Get(); break;
            }
        }
        if (pso != boundPso) {
            list->SetPipelineState(pso);
            boundPso = pso;
        }
        if (item.frameConstants != boundFrame) {
            list->SetGraphicsRootConstantBufferView(kMeshSlotFrame, item.frameConstants);
            boundFrame = item.frameConstants;
        }
        if (item.pointLights != boundLights) {
            list->SetGraphicsRootShaderResourceView(kMeshSlotLights, item.pointLights);
            boundLights = item.pointLights;
        }
        list->SetGraphicsRootConstantBufferView(kMeshSlotDraw, item.drawConstants);
        // The depth pass reads only the base colour alpha (PSDepthMask), but
        // every table is bound either way: a table left unset is invalid
        BindMaterialTextures(list, &item.material);

        if (item.mesh != boundMesh) {
            list->IASetVertexBuffers(0, 1, &gm.vbv);
            list->IASetIndexBuffer(&gm.ibv);
            boundMesh = item.mesh;
        }
        list->DrawIndexedInstanced(item.indexCount, 1, item.firstIndex, 0, 0);
    }
}

// ── Selection outline ──────────────────────────────────────────────────────

bool D3D12Renderer::CreateOutlinePipeline() {
    if (!m_meshVS || !m_rootSignature) return false;

    // ── Mask: the mesh VS and root signature, mesh_shader.hlsl's PSMask ────
    // PSMask reads the base colour alpha and the material's alpha mode and
    // cutoff, so a Mask material's cut-out pixels are not outlined (PBR step 6)
    ComPtr<ID3DBlob> mask_ps, err;
    if (FAILED(CompileShaderFile(L"mesh_shader.hlsl", "PSMask", "ps_5_0", &mask_ps, &err))) {
        if (err) printf("Renderer: outline mask PS error: %s\n", static_cast<char*>(err->GetBufferPointer()));
        return false;
    }

    // Same input layout as the mesh pipeline: the mask PSOs reuse its VS
    D3D12_INPUT_ELEMENT_DESC input_layout[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0,  0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"NORMAL",   0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT,    0, 24, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"COLOR",    0, DXGI_FORMAT_R8G8B8A8_UNORM,  0, 32, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"TANGENT",  0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 36, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
    };

    D3D12_GRAPHICS_PIPELINE_STATE_DESC mask = {};
    mask.pRootSignature        = m_rootSignature.Get();
    mask.VS                    = {m_meshVS->GetBufferPointer(), m_meshVS->GetBufferSize()};
    mask.PS                    = {mask_ps->GetBufferPointer(), mask_ps->GetBufferSize()};
    mask.InputLayout           = {input_layout, _countof(input_layout)};
    mask.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    mask.NumRenderTargets      = 1;
    mask.RTVFormats[0]         = DXGI_FORMAT_R8G8_UNORM;
    mask.DSVFormat             = DXGI_FORMAT_D32_FLOAT;
    mask.SampleMask            = UINT_MAX;
    mask.SampleDesc            = {1, 0};
    mask.RasterizerState.FillMode              = D3D12_FILL_MODE_SOLID;
    mask.RasterizerState.CullMode              = D3D12_CULL_MODE_BACK; // same as the mesh pass
    mask.RasterizerState.FrontCounterClockwise = TRUE;
    mask.RasterizerState.DepthClipEnable       = TRUE;

    // "Visible": where the selection itself won the depth test in the scene
    // pass. Same VS + same vertices = bit-identical depth, so LESS_EQUAL is exact
    mask.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_RED;
    mask.DepthStencilState.DepthEnable    = TRUE;
    mask.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
    mask.DepthStencilState.DepthFunc      = D3D12_COMPARISON_FUNC_LESS_EQUAL;
    if (FAILED(m_device->CreateGraphicsPipelineState(&mask, IID_PPV_ARGS(&m_outlineMaskVisiblePSO)))) return false;

    // "Covered": the whole silhouette, hidden parts included
    mask.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_GREEN;
    mask.DepthStencilState.DepthEnable = FALSE;
    if (FAILED(m_device->CreateGraphicsPipelineState(&mask, IID_PPV_ARGS(&m_outlineMaskCoveredPSO)))) return false;

    // ── Edge: full-screen pass over the view ───────────────────────────────
    // b0: color(4) + width(1) + hiddenAlpha(1) + pad(2) = 8 root constants
    // t0: the view's mask
    D3D12_DESCRIPTOR_RANGE range = {};
    range.RangeType          = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    range.NumDescriptors     = 1;
    range.BaseShaderRegister = 0;

    D3D12_ROOT_PARAMETER params[2] = {};
    params[0].ParameterType            = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    params[0].Constants.ShaderRegister = 0;
    params[0].Constants.Num32BitValues = 8;
    params[0].ShaderVisibility         = D3D12_SHADER_VISIBILITY_PIXEL;
    params[1].ParameterType                       = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    params[1].DescriptorTable.NumDescriptorRanges = 1;
    params[1].DescriptorTable.pDescriptorRanges   = &range;
    params[1].ShaderVisibility                    = D3D12_SHADER_VISIBILITY_PIXEL;

    D3D12_ROOT_SIGNATURE_DESC rs = {};
    rs.NumParameters = 2;
    rs.pParameters   = params;

    ComPtr<ID3DBlob> rs_blob;
    if (FAILED(D3D12SerializeRootSignature(&rs, D3D_ROOT_SIGNATURE_VERSION_1, &rs_blob, &err))) {
        if (err) printf("Renderer: outline RS error: %s\n", static_cast<char*>(err->GetBufferPointer()));
        return false;
    }
    if (FAILED(m_device->CreateRootSignature(0, rs_blob->GetBufferPointer(), rs_blob->GetBufferSize(),
                                             IID_PPV_ARGS(&m_outlineEdgeRootSig))))
        return false;

    // Each pixel OUTSIDE the silhouette looks for silhouette pixels within
    // gWidth (a disc, so corners are round). Found: outline colour, full alpha
    // if any of them is visible, gHiddenAlpha if all are behind other geometry.
    // Load() on exact pixels: the mask and the view are the same size.
    static const char* k_edgeSrc = R"hlsl(
        cbuffer Outline : register(b0) {
            float4 gColor;
            float  gWidth;
            float  gHiddenAlpha;
            float2 gPad;
        };
        Texture2D<float2> gMask : register(t0);

        float4 VSEdge(uint id : SV_VertexID) : SV_POSITION {
            // Full-screen triangle: (-1,1), (3,1), (-1,-3)
            float2 uv = float2((id << 1) & 2, id & 2);
            return float4(uv * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);
        }

        float4 PSEdge(float4 pos : SV_POSITION) : SV_TARGET {
            uint w, h;
            gMask.GetDimensions(w, h);
            const int2 pixel = int2(pos.xy);

            // Inside the selection: no outline over the object itself
            if (gMask.Load(int3(pixel, 0)).g > 0.0) discard;

            const int   radius   = (int)ceil(gWidth);
            const float radiusSq = gWidth * gWidth + 0.5;
            float visible = 0.0, covered = 0.0;

            [loop] for (int y = -radius; y <= radius; ++y) {
                [loop] for (int x = -radius; x <= radius; ++x) {
                    if ((float)(x * x + y * y) > radiusSq) continue;
                    const int2   q = clamp(pixel + int2(x, y), int2(0, 0), int2(w, h) - 1);
                    const float2 m = gMask.Load(int3(q, 0));
                    visible = max(visible, m.r);
                    covered = max(covered, m.g);
                }
            }

            if (covered <= 0.0) discard;
            return float4(gColor.rgb, gColor.a * (visible > 0.0 ? 1.0 : gHiddenAlpha));
        }
    )hlsl";

    ComPtr<ID3DBlob> edge_vs, edge_ps;
    if (FAILED(D3DCompile(k_edgeSrc, strlen(k_edgeSrc), "outline_edge", nullptr, nullptr, "VSEdge", "vs_5_0",
                          kShaderCompileFlags, 0, &edge_vs, &err)) ||
        FAILED(D3DCompile(k_edgeSrc, strlen(k_edgeSrc), "outline_edge", nullptr, nullptr, "PSEdge", "ps_5_0",
                          kShaderCompileFlags, 0, &edge_ps, &err))) {
        if (err) printf("Renderer: outline edge shader error: %s\n", static_cast<char*>(err->GetBufferPointer()));
        return false;
    }

    D3D12_GRAPHICS_PIPELINE_STATE_DESC edge = {};
    edge.pRootSignature        = m_outlineEdgeRootSig.Get();
    edge.VS                    = {edge_vs->GetBufferPointer(), edge_vs->GetBufferSize()};
    edge.PS                    = {edge_ps->GetBufferPointer(), edge_ps->GetBufferSize()};
    edge.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    edge.NumRenderTargets      = 1;
    edge.RTVFormats[0]         = DXGI_FORMAT_R8G8B8A8_UNORM;
    edge.DSVFormat             = DXGI_FORMAT_UNKNOWN; // no depth: the mask already knows what's hidden
    edge.SampleMask            = UINT_MAX;
    edge.SampleDesc            = {1, 0};
    edge.RasterizerState.FillMode        = D3D12_FILL_MODE_SOLID;
    edge.RasterizerState.CullMode        = D3D12_CULL_MODE_NONE;
    edge.RasterizerState.DepthClipEnable = TRUE;

    D3D12_RENDER_TARGET_BLEND_DESC& blend = edge.BlendState.RenderTarget[0];
    blend.BlendEnable           = TRUE;
    blend.SrcBlend              = D3D12_BLEND_SRC_ALPHA;
    blend.DestBlend             = D3D12_BLEND_INV_SRC_ALPHA;
    blend.BlendOp               = D3D12_BLEND_OP_ADD;
    blend.SrcBlendAlpha         = D3D12_BLEND_ONE;
    blend.DestBlendAlpha        = D3D12_BLEND_INV_SRC_ALPHA;
    blend.BlendOpAlpha          = D3D12_BLEND_OP_ADD;
    blend.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;

    if (FAILED(m_device->CreateGraphicsPipelineState(&edge, IID_PPV_ARGS(&m_outlineEdgePSO)))) return false;

    printf("Renderer: outline pipeline ready\n");
    return true;
}

void D3D12Renderer::DrawOutline(const MeshHandle* meshes, const mat4* worldMatrices, const uint32_t count,
                                const OutlineStyle& style, const Material* materials) {
    if (!m_currentList || !meshes || !worldMatrices || count == 0) return;
    if (!m_outlineMaskVisiblePSO || !m_outlineMaskCoveredPSO || !m_outlineEdgePSO) return;
    TonemapCurrentView(); // an overlay: the scene phase ends here
    MarkPass(RenderPass::Outline);
    if (!EnsureFrameConstants()) return; // ring full (logged)

    RenderView& v = m_views[m_currentView];
    if (!v.mask) return;
    ID3D12GraphicsCommandList* list = m_currentList;

    // Each mesh's DrawConstants are written once and used by both mask
    // passes. With materials, the mask PS clips a Mask material's cut-out
    // pixels like the scene pass did; without, every mesh is the default
    // (opaque) material. 0 = skipped (dead mesh, or the ring is full)
    const Material                         kOpaque; // the default material: white, opaque
    std::vector<D3D12_GPU_VIRTUAL_ADDRESS> drawConstants(count, 0);
    for (uint32_t i = 0; i < count; ++i) {
        const MeshHandle mesh = meshes[i];
        if (mesh == INVALID_MESH || mesh >= MAX_MESHES || !m_meshes[mesh].alive) continue;
        drawConstants[i] = PushDrawConstants(worldMatrices[i], materials ? materials[i] : kOpaque);
    }

    const D3D12_CPU_DESCRIPTOR_HANDLE viewRtv = v.rtvHeap->GetCPUDescriptorHandleForHeapStart();
    const D3D12_CPU_DESCRIPTOR_HANDLE maskRtv = v.maskRtvHeap->GetCPUDescriptorHandleForHeapStart();
    const D3D12_CPU_DESCRIPTOR_HANDLE dsv     = v.dsvHeap->GetCPUDescriptorHandleForHeapStart();

    // ── 1. Mask: selection into R (visible parts) and G (all of it) ────────
    TransitionBarrier(list, v.mask.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                      D3D12_RESOURCE_STATE_RENDER_TARGET);
    const float zero[4] = {0.f, 0.f, 0.f, 0.f};
    list->ClearRenderTargetView(maskRtv, zero, 0, nullptr);
    list->OMSetRenderTargets(1, &maskRtv, FALSE, &dsv); // the scene's depth, tested but not written

    ID3D12DescriptorHeap* heaps[] = {m_srvHeap.Get()};
    list->SetDescriptorHeaps(1, heaps);
    list->SetGraphicsRootSignature(m_rootSignature.Get());
    list->SetGraphicsRootConstantBufferView(kMeshSlotFrame, m_frameConstantsAddress);
    list->SetGraphicsRootShaderResourceView(kMeshSlotLights, m_pointLightsAddress); // unread, never unset
    // Defaults first, so no table is ever unset; per mesh below when materials are given
    BindMaterialTextures(list, nullptr);
    list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

    ID3D12PipelineState* passes[] = {m_outlineMaskVisiblePSO.Get(), m_outlineMaskCoveredPSO.Get()};
    for (ID3D12PipelineState* pso : passes) {
        list->SetPipelineState(pso);
        for (uint32_t i = 0; i < count; ++i) {
            // drawConstants[i] != 0 already means a live mesh; the bound check
            // is repeated so /analyze can see the index is in range
            const MeshHandle mesh = meshes[i];
            if (drawConstants[i] == 0 || mesh >= MAX_MESHES) continue;
            const GPUMesh& gm = m_meshes[mesh];
            list->SetGraphicsRootConstantBufferView(kMeshSlotDraw, drawConstants[i]);
            if (materials) BindMaterialTextures(list, &materials[i]); // PSMask reads the base colour alpha
            list->IASetVertexBuffers(0, 1, &gm.vbv);
            list->IASetIndexBuffer(&gm.ibv);
            list->DrawIndexedInstanced(gm.indexCount, 1, 0, 0, 0);
        }
    }

    TransitionBarrier(list, v.mask.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET,
                      D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);

    // ── 2. Edge: outline blended over the view ─────────────────────────────
    list->OMSetRenderTargets(1, &viewRtv, FALSE, nullptr);
    list->SetPipelineState(m_outlineEdgePSO.Get());
    list->SetGraphicsRootSignature(m_outlineEdgeRootSig.Get());

    D3D12_GPU_DESCRIPTOR_HANDLE maskSrv = m_srvHeap->GetGPUDescriptorHandleForHeapStart();
    maskSrv.ptr += static_cast<UINT64>(OUTLINE_MASK_SLOT_BASE + m_currentView) * m_srvDescriptorSize;
    list->SetGraphicsRootDescriptorTable(1, maskSrv);

    const float constants[8] = {style.color.x, style.color.y, style.color.z, style.color.w,
                                style.widthPixels < 0.f ? 0.f : (style.widthPixels > 16.f ? 16.f : style.widthPixels),
                                style.hiddenAlpha, 0.f, 0.f};
    list->SetGraphicsRoot32BitConstants(0, 8, constants, 0);
    list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    list->DrawInstanced(3, 1, 0, 0);

    // Leave the view as TonemapCurrentView set it, for anything drawn after (debug lines)
    list->OMSetRenderTargets(1, &viewRtv, FALSE, &dsv);
}

// ── Tonemap ────────────────────────────────────────────────────────────────

bool D3D12Renderer::CreateTonemapPipeline() {
    // Slot 0: 4 root constants — exposure scale + pad (b0), pixel
    // Slot 1: descriptor table — the view's HDR SRV (t0), pixel
    // No sampler: the pass Loads exact pixels (HDR target and view are the same size)
    D3D12_DESCRIPTOR_RANGE range = {};
    range.RangeType          = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    range.NumDescriptors     = 1;
    range.BaseShaderRegister = 0;

    D3D12_ROOT_PARAMETER params[2] = {};
    params[0].ParameterType            = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    params[0].Constants.ShaderRegister = 0;
    params[0].Constants.Num32BitValues = 4;
    params[0].ShaderVisibility         = D3D12_SHADER_VISIBILITY_PIXEL;
    params[1].ParameterType                       = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    params[1].DescriptorTable.NumDescriptorRanges = 1;
    params[1].DescriptorTable.pDescriptorRanges   = &range;
    params[1].ShaderVisibility                    = D3D12_SHADER_VISIBILITY_PIXEL;

    D3D12_ROOT_SIGNATURE_DESC rs = {};
    rs.NumParameters = 2;
    rs.pParameters   = params;

    ComPtr<ID3DBlob> rs_blob, err;
    if (FAILED(D3D12SerializeRootSignature(&rs, D3D_ROOT_SIGNATURE_VERSION_1, &rs_blob, &err))) {
        if (err) printf("Renderer: tonemap RS error: %s\n", static_cast<char*>(err->GetBufferPointer()));
        return false;
    }
    if (FAILED(m_device->CreateRootSignature(0, rs_blob->GetBufferPointer(), rs_blob->GetBufferSize(),
                                             IID_PPV_ARGS(&m_tonemapRootSig))))
        return false;

    // From file, like the mesh shader: it shares color_common.hlsl with it
    ComPtr<ID3DBlob> vs, ps;
    if (FAILED(CompileShaderFile(L"tonemap.hlsl", "VSTonemap", "vs_5_0", &vs, &err))) {
        if (err) printf("Renderer: tonemap VS error: %s\n", static_cast<char*>(err->GetBufferPointer()));
        else printf("Renderer: %ls not found\n", PathNextToRenderer(L"tonemap.hlsl").c_str());
        return false;
    }
    if (FAILED(CompileShaderFile(L"tonemap.hlsl", "PSTonemap", "ps_5_0", &ps, &err))) {
        if (err) printf("Renderer: tonemap PS error: %s\n", static_cast<char*>(err->GetBufferPointer()));
        return false;
    }

    D3D12_GRAPHICS_PIPELINE_STATE_DESC pso = {};
    pso.pRootSignature        = m_tonemapRootSig.Get();
    pso.VS                    = {vs->GetBufferPointer(), vs->GetBufferSize()};
    pso.PS                    = {ps->GetBufferPointer(), ps->GetBufferSize()};
    pso.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    pso.NumRenderTargets      = 1;
    pso.RTVFormats[0]         = VIEW_FORMAT;
    pso.DSVFormat             = DXGI_FORMAT_UNKNOWN; // no depth: it covers every pixel
    pso.SampleMask            = UINT_MAX;
    pso.SampleDesc            = {1, 0};
    pso.RasterizerState.FillMode        = D3D12_FILL_MODE_SOLID;
    pso.RasterizerState.CullMode        = D3D12_CULL_MODE_NONE;
    pso.RasterizerState.DepthClipEnable = TRUE;
    pso.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL; // opaque

    if (FAILED(m_device->CreateGraphicsPipelineState(&pso, IID_PPV_ARGS(&m_tonemapPSO)))) {
        printf("Renderer: tonemap PSO creation failed\n");
        return false;
    }

    printf("Renderer: tonemap pipeline ready\n");
    return true;
}

void D3D12Renderer::TonemapCurrentView() {
    if (!m_currentList || m_viewTonemapped) return;
    m_viewTonemapped = true;

    // The scene phase ends here: its draws are recorded now (RecordMeshQueue
    // marks Depth prepass and Shading; without the prepass they stay in the
    // Shading pass BeginView marked)
    RecordMeshQueue();
    MarkPass(RenderPass::Tonemap); // the overlay that called this marks its own pass next

    RenderView&                v    = m_views[m_currentView];
    ID3D12GraphicsCommandList* list = m_currentList;

    // The scene is done: its HDR colour becomes the pass's input
    TransitionBarrier(list, v.hdr.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET,
                      D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);

    const D3D12_CPU_DESCRIPTOR_HANDLE viewRtv = v.rtvHeap->GetCPUDescriptorHandleForHeapStart();
    const D3D12_CPU_DESCRIPTOR_HANDLE dsv     = v.dsvHeap->GetCPUDescriptorHandleForHeapStart();
    list->OMSetRenderTargets(1, &viewRtv, FALSE, nullptr);

    D3D12_GPU_DESCRIPTOR_HANDLE hdrSrv = m_srvHeap->GetGPUDescriptorHandleForHeapStart();
    hdrSrv.ptr += static_cast<UINT64>(HDR_SRV_SLOT_BASE + m_currentView) * m_srvDescriptorSize;

    // Unlit / Normals: exact colours, so no exposure and no ACES (gRawColor)
    const bool  raw          = ViewModeSkipsTonemap(m_viewMode);
    const float constants[4] = {raw ? 1.f : nox::render::ExposureScale(m_exposureEV), raw ? 1.f : 0.f, 0.f, 0.f};

    list->SetPipelineState(m_tonemapPSO.Get());
    list->SetGraphicsRootSignature(m_tonemapRootSig.Get());
    ID3D12DescriptorHeap* heaps[] = {m_srvHeap.Get()};
    list->SetDescriptorHeaps(1, heaps);
    list->SetGraphicsRoot32BitConstants(0, 4, constants, 0);
    list->SetGraphicsRootDescriptorTable(1, hdrSrv);
    list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    list->DrawInstanced(3, 1, 0, 0);

    // The overlay phase: the display target, with the scene's depth for the
    // depth-tested overlays
    list->OMSetRenderTargets(1, &viewRtv, FALSE, &dsv);
}


// ── Texture heap ───────────────────────────────────────────────────────────

bool D3D12Renderer::CreateTextureHeap() {
    D3D12_DESCRIPTOR_HEAP_DESC desc = {};
    desc.Type           = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    desc.NumDescriptors = TEXTURE_HEAP_SIZE; // textures, one outline-mask SRV per view, the debug font atlas
    desc.Flags          = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    if (FAILED(m_device->CreateDescriptorHeap(&desc, IID_PPV_ARGS(&m_srvHeap)))) return false;
    m_srvDescriptorSize = m_device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    return true;
}

bool D3D12Renderer::CreateWhiteTexture() {
    // 1.0 is 1.0 in either colour space; linear skips the decode. The default
    // for base colour, metallic-roughness (factors pass through), occlusion
    // (none) and emissive (the colour and intensity alone)
    const uint8_t white[4] = {255, 255, 255, 255};
    m_whiteTexture = UploadTexture(white, 1, 1, false);

    // The empty normal map: (0.5, 0.5, 1) decodes to +Z in tangent space, the
    // vertex normal unchanged. 128 rather than 127.5: the 0.002 tilt is far
    // below anything visible, and the shader renormalises
    const uint8_t flat[4] = {128, 128, 255, 255};
    m_flatNormalTexture = UploadTexture(flat, 1, 1, false);
    return m_whiteTexture != INVALID_TEXTURE && m_flatNormalTexture != INVALID_TEXTURE;
}

D3D12_GPU_DESCRIPTOR_HANDLE D3D12Renderer::TextureOr(const TextureHandle texture, const TextureHandle fallback) const {
    if (texture != INVALID_TEXTURE && texture < MAX_TEXTURES && m_textures[texture].alive &&
        !m_textures[texture].pendingDestroy)
        return m_textures[texture].gpuHandle;
    return m_textures[fallback].gpuHandle;
}

void D3D12Renderer::BindMaterialTextures(ID3D12GraphicsCommandList* list, const Material* material) const {
    const Material none;
    const Material& m = material ? *material : none;
    list->SetGraphicsRootDescriptorTable(kMeshSlotTexture, TextureOr(m.texture, m_whiteTexture));
    list->SetGraphicsRootDescriptorTable(kMeshSlotMetalRough, TextureOr(m.metallicRoughnessTexture, m_whiteTexture));
    list->SetGraphicsRootDescriptorTable(kMeshSlotNormal, TextureOr(m.normalTexture, m_flatNormalTexture));
    list->SetGraphicsRootDescriptorTable(kMeshSlotOcclusion, TextureOr(m.occlusionTexture, m_whiteTexture));
    list->SetGraphicsRootDescriptorTable(kMeshSlotEmissive, TextureOr(m.emissiveTexture, m_whiteTexture));
}

// ── Texture upload ──────────────────────────────────────────────────────────

ComPtr<ID3D12Resource> D3D12Renderer::UploadTexture2D(const uint8_t* pixels, const uint32_t width,
                                                      const uint32_t height, const DXGI_FORMAT format,
                                                      const uint32_t bytesPerPixel, const uint32_t mipCount) {
    // 16 levels covers 32768x32768, past D3D12's 16384 limit
    constexpr uint32_t kMaxMips = 16;
    if (!pixels || width == 0 || height == 0 || mipCount == 0 || mipCount > kMaxMips) return nullptr;

    D3D12_HEAP_PROPERTIES defaultHeap = {};
    defaultHeap.Type = D3D12_HEAP_TYPE_DEFAULT;

    D3D12_RESOURCE_DESC texDesc = {};
    texDesc.Dimension        = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    texDesc.Width            = width;
    texDesc.Height           = height;
    texDesc.DepthOrArraySize = 1;
    texDesc.MipLevels        = static_cast<UINT16>(mipCount);
    texDesc.Format           = format;
    texDesc.SampleDesc       = {1, 0};
    texDesc.Layout           = D3D12_TEXTURE_LAYOUT_UNKNOWN;

    ComPtr<ID3D12Resource> texResource;
    if (FAILED(m_device->CreateCommittedResource(
        &defaultHeap, D3D12_HEAP_FLAG_NONE, &texDesc,
        D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&texResource)))) {
        printf("Renderer: texture CreateCommittedResource failed (%ux%u, %u mips)\n", width, height, mipCount);
        return nullptr;
    }

    // Where each level goes in the upload buffer. GetCopyableFootprints
    // applies both alignment rules: row pitch a multiple of 256 bytes
    // (D3D12_TEXTURE_DATA_PITCH_ALIGNMENT, the F9 bug) and each level's
    // offset a multiple of 512 (D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT)
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprints[kMaxMips] = {};
    UINT                               rowCounts[kMaxMips]  = {};
    UINT64                             rowSizes[kMaxMips]   = {};
    UINT64                             uploadSize           = 0;
    m_device->GetCopyableFootprints(&texDesc, 0, mipCount, 0, footprints, rowCounts, rowSizes, &uploadSize);

    D3D12_HEAP_PROPERTIES uploadHeap = {};
    uploadHeap.Type = D3D12_HEAP_TYPE_UPLOAD;

    D3D12_RESOURCE_DESC bufDesc = {};
    bufDesc.Dimension        = D3D12_RESOURCE_DIMENSION_BUFFER;
    bufDesc.Width            = uploadSize;
    bufDesc.Height           = 1;
    bufDesc.DepthOrArraySize = 1;
    bufDesc.MipLevels        = 1;
    bufDesc.SampleDesc       = {1, 0};
    bufDesc.Layout           = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

    ComPtr<ID3D12Resource> uploadBuf;
    if (FAILED(m_device->CreateCommittedResource(
        &uploadHeap, D3D12_HEAP_FLAG_NONE, &bufDesc,
        D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&uploadBuf)))) {
        return nullptr;
    }

    void* mapped = nullptr;
    const D3D12_RANGE readRange = {0, 0};
    if (FAILED(uploadBuf->Map(0, &readRange, &mapped))) return nullptr;

    // Row by row into each level's footprint: the source rows are tightly
    // packed, the upload rows are padded to the pitch. A single memcpy
    // would put the padding in the image (F9)
    auto*          mappedBytes = static_cast<uint8_t*>(mapped);
    const uint8_t* level       = pixels;
    for (uint32_t mip = 0; mip < mipCount; ++mip) {
        const uint32_t levelWidth  = (width >> mip) > 0 ? (width >> mip) : 1;
        const uint32_t levelHeight = (height >> mip) > 0 ? (height >> mip) : 1;
        const uint64_t rowPitch    = static_cast<uint64_t>(levelWidth) * bytesPerPixel;

        uint8_t* dstLevel = mappedBytes + footprints[mip].Offset;
        for (uint32_t row = 0; row < levelHeight; ++row) {
            memcpy(dstLevel + static_cast<uint64_t>(row) * footprints[mip].Footprint.RowPitch,
                   level + static_cast<uint64_t>(row) * rowPitch,
                   rowPitch);
        }
        level += rowPitch * levelHeight;
    }
    uploadBuf->Unmap(0, nullptr);

    m_uploadAllocator->Reset();
    m_uploadList->Reset(m_uploadAllocator.Get(), nullptr);

    for (uint32_t mip = 0; mip < mipCount; ++mip) {
        D3D12_TEXTURE_COPY_LOCATION dst = {};
        dst.pResource        = texResource.Get();
        dst.Type             = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        dst.SubresourceIndex = mip;

        D3D12_TEXTURE_COPY_LOCATION src = {};
        src.pResource       = uploadBuf.Get();
        src.Type            = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        src.PlacedFootprint = footprints[mip];

        m_uploadList->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
    }

    // TransitionBarrier covers every subresource, so all levels at once
    TransitionBarrier(m_uploadList.Get(), texResource.Get(),
                      D3D12_RESOURCE_STATE_COPY_DEST,
                      D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    m_uploadList->Close();

    ID3D12CommandList* lists[] = {m_uploadList.Get()};
    m_commandQueue->ExecuteCommandLists(1, lists);
    WaitForGPU();

    return texResource;
}

TextureHandle D3D12Renderer::UploadTexture(const uint8_t* rgba, uint32_t width, uint32_t height, const bool srgb,
                                           const uint32_t mipCount) {
    if (!rgba || width == 0 || height == 0 || mipCount == 0) return INVALID_TEXTURE;

    // No more levels than a full chain down to 1x1
    uint32_t fullChain = 1;
    for (uint32_t w = width, h = height; w > 1 || h > 1; ++fullChain) {
        w = w > 1 ? w / 2 : 1;
        h = h > 1 ? h / 2 : 1;
    }
    if (mipCount > fullChain) return INVALID_TEXTURE;

    uint32_t slot = INVALID_TEXTURE;
    for (uint32_t i = 0; i < MAX_TEXTURES; ++i) {
        if (!m_textures[i].alive) { slot = i; break; }
    }
    if (slot == INVALID_TEXTURE) {
        printf("Renderer: UploadTexture — texture pool full\n");
        return INVALID_TEXTURE;
    }

    // sRGB colour: the _SRGB format makes the sampler decode to linear (and
    // filter in linear, which a decode in the shader can't do correctly).
    // The bytes are identical; only how they are read differs
    const DXGI_FORMAT format = srgb ? DXGI_FORMAT_R8G8B8A8_UNORM_SRGB : DXGI_FORMAT_R8G8B8A8_UNORM;

    ComPtr<ID3D12Resource> texResource = UploadTexture2D(rgba, width, height, format, 4, mipCount);
    if (!texResource) {
        printf("Renderer: UploadTexture failed\n");
        return INVALID_TEXTURE;
    }

    D3D12_CPU_DESCRIPTOR_HANDLE cpuHandle = m_srvHeap->GetCPUDescriptorHandleForHeapStart();
    D3D12_GPU_DESCRIPTOR_HANDLE gpuHandle = m_srvHeap->GetGPUDescriptorHandleForHeapStart();
    cpuHandle.ptr += static_cast<uint64_t>(slot) * m_srvDescriptorSize;
    gpuHandle.ptr += static_cast<uint64_t>(slot) * m_srvDescriptorSize;

    D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
    srvDesc.Format                    = format;
    srvDesc.ViewDimension             = D3D12_SRV_DIMENSION_TEXTURE2D;
    srvDesc.Shader4ComponentMapping   = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    srvDesc.Texture2D.MipLevels       = mipCount; // every level
    m_device->CreateShaderResourceView(texResource.Get(), &srvDesc, cpuHandle);

    GPUTexture& t = m_textures[slot];
    t.resource  = std::move(texResource);
    t.cpuHandle = cpuHandle;
    t.gpuHandle = gpuHandle;
    t.alive     = true;

    printf("Renderer: UploadTexture slot=%u %ux%u %u mips %s\n", slot, width, height, mipCount,
           srgb ? "sRGB" : "linear");
    return slot;
}

void D3D12Renderer::DestroyTexture(TextureHandle texture) {
    if (texture == INVALID_TEXTURE || texture >= MAX_TEXTURES) return;
    if (!m_textures[texture].alive) return;

    if (m_frameInFlight) {
        // Recorded lists may still sample it: free it at the end of EndFrame
        if (!m_textures[texture].pendingDestroy) {
            m_textures[texture].pendingDestroy = true;
            m_deferredTextureDestroys.push_back(texture);
        }
        return;
    }

    WaitForGPU();
    m_textures[texture] = {};
}

extern "C" __declspec(dllexport) IRenderer* CreateRenderer() { return new D3D12Renderer(); }
extern "C" __declspec(dllexport) void DestroyRenderer(const IRenderer* renderer) { delete renderer; }
// ── Debug draw pipeline ─────────────────────────────────────────────────────

bool D3D12Renderer::CreateDebugPipeline() {
    // HLSL compiled from memory — avoids a separate file and the CWD path problem.
    // VS transforms positions with a precomputed WVP; PS outputs a solid colour.
    static const char* k_src = R"hlsl(
cbuffer PerDraw : register(b0) { row_major float4x4 gWVP; };
cbuffer PerColor : register(b1) { float3 gColor; float gPad; };
float4 VSMain(float3 pos : POSITION) : SV_POSITION { return mul(float4(pos,1.f),gWVP); }
float4 PSMain()                      : SV_TARGET    { return float4(gColor,1.f); }
)hlsl";

    ComPtr<ID3DBlob> vs, ps, err;

    if (FAILED(D3DCompile(k_src, strlen(k_src), "debug_shader", nullptr, nullptr,
                          "VSMain", "vs_5_0", kShaderCompileFlags, 0, &vs, &err))) {
        if (err) printf("Renderer: debug VS error: %s\n", static_cast<char*>(err->GetBufferPointer()));
        return false;
    }
    if (FAILED(D3DCompile(k_src, strlen(k_src), "debug_shader", nullptr, nullptr,
                          "PSMain", "ps_5_0", kShaderCompileFlags, 0, &ps, &err))) {
        if (err) printf("Renderer: debug PS error: %s\n", static_cast<char*>(err->GetBufferPointer()));
        return false;
    }

    // Root signature: slot 0 = 16 floats (WVP, vertex), slot 1 = 4 floats (RGB + pad, pixel)
    // Total: 20 DWORDs — well within the 64-DWORD limit.
    D3D12_ROOT_PARAMETER params[2] = {};
    params[0].ParameterType            = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    params[0].Constants.ShaderRegister = 0;
    params[0].Constants.RegisterSpace  = 0;
    params[0].Constants.Num32BitValues = 16; // float4x4 WVP
    params[0].ShaderVisibility         = D3D12_SHADER_VISIBILITY_VERTEX;

    params[1].ParameterType            = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    params[1].Constants.ShaderRegister = 1;
    params[1].Constants.RegisterSpace  = 0;
    params[1].Constants.Num32BitValues = 4; // float3 color + 1 pad (matches cbuffer layout)
    params[1].ShaderVisibility         = D3D12_SHADER_VISIBILITY_PIXEL;

    D3D12_ROOT_SIGNATURE_DESC rsDesc = {};
    rsDesc.NumParameters = 2;
    rsDesc.pParameters   = params;
    rsDesc.Flags         = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;

    ComPtr<ID3DBlob> rsBlob, rsErr;
    if (FAILED(D3D12SerializeRootSignature(&rsDesc, D3D_ROOT_SIGNATURE_VERSION_1, &rsBlob, &rsErr))) {
        if (rsErr) printf("Renderer: debug RS error: %s\n", static_cast<char*>(rsErr->GetBufferPointer()));
        return false;
    }
    if (FAILED(m_device->CreateRootSignature(0, rsBlob->GetBufferPointer(), rsBlob->GetBufferSize(),
                                             IID_PPV_ARGS(&m_debugRootSig)))) return false;

    // Input layout: POSITION float3 only (no normals, UVs, or colours needed)
    D3D12_INPUT_ELEMENT_DESC layout[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0}
    };

    D3D12_GRAPHICS_PIPELINE_STATE_DESC pso = {};
    pso.pRootSignature     = m_debugRootSig.Get();
    pso.VS                 = {vs->GetBufferPointer(), vs->GetBufferSize()};
    pso.PS                 = {ps->GetBufferPointer(), ps->GetBufferSize()};
    pso.InputLayout        = {layout, 1};
    pso.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_LINE;
    pso.NumRenderTargets   = 1;
    pso.RTVFormats[0]      = DXGI_FORMAT_R8G8B8A8_UNORM; // matches offscreen target
    pso.DSVFormat          = DXGI_FORMAT_D32_FLOAT;
    pso.SampleMask         = UINT_MAX; // must be non-zero; 0 discards all pixel output
    pso.SampleDesc.Count   = 1;

    // Opaque blend (no transparency needed for debug lines)
    pso.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;

    // No culling — lines have no winding order
    pso.RasterizerState.FillMode        = D3D12_FILL_MODE_SOLID;
    pso.RasterizerState.CullMode        = D3D12_CULL_MODE_NONE;
    pso.RasterizerState.DepthClipEnable = TRUE;

    // Depth disabled — colliders always visible through scene geometry
    pso.DepthStencilState.DepthEnable    = FALSE;
    pso.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;

    if (FAILED(m_device->CreateGraphicsPipelineState(&pso, IID_PPV_ARGS(&m_debugPSO)))) {
        printf("Renderer: debug PSO creation failed\n");
        return false;
    }

    // Depth-tested variant: same shader and layout, hidden behind scene geometry.
    // Depth writes stay off so debug lines never occlude each other or later draws.
    pso.DepthStencilState.DepthEnable    = TRUE;
    pso.DepthStencilState.DepthFunc      = D3D12_COMPARISON_FUNC_LESS_EQUAL; // matches the mesh PSO
    pso.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;

    if (FAILED(m_device->CreateGraphicsPipelineState(&pso, IID_PPV_ARGS(&m_debugPSODepth)))) {
        printf("Renderer: depth-tested debug PSO creation failed\n");
        return false;
    }

    // ── Dynamic line buffers (DrawDebugLines) ──────────────────────────────
    // UPLOAD heap, mapped for the renderer's lifetime. The GPU reads vertices
    // straight from here — fine for debug-scale data, avoids a copy per frame.
    static_assert(sizeof(vec3) == 3 * sizeof(float), "vec3 must be tightly packed for the line VB");

    D3D12_HEAP_PROPERTIES upload_heap = {};
    upload_heap.Type = D3D12_HEAP_TYPE_UPLOAD;

    D3D12_RESOURCE_DESC line_desc = {};
    line_desc.Dimension        = D3D12_RESOURCE_DIMENSION_BUFFER;
    line_desc.Width            = static_cast<UINT64>(MAX_DEBUG_LINE_VERTS) * sizeof(vec3);
    line_desc.Height           = 1;
    line_desc.DepthOrArraySize = 1;
    line_desc.MipLevels        = 1;
    line_desc.SampleDesc       = {1, 0};
    line_desc.Layout           = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

    for (uint32_t i = 0; i < FRAME_COUNT; ++i) {
        if (FAILED(m_device->CreateCommittedResource(&upload_heap, D3D12_HEAP_FLAG_NONE, &line_desc,
                                                     D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                                     IID_PPV_ARGS(&m_debugLineBuffers[i])))) {
            printf("Renderer: debug line buffer creation failed\n");
            return false;
        }
        m_debugLineBuffers[i]->SetName(L"DebugLineBuffer");

        void* mapped = nullptr;
        const D3D12_RANGE read_range = {0, 0}; // CPU never reads it back
        if (FAILED(m_debugLineBuffers[i]->Map(0, &read_range, &mapped))) {
            printf("Renderer: debug line buffer map failed\n");
            return false;
        }
        m_debugLineMapped[i] = static_cast<vec3*>(mapped);
    }

    printf("Renderer: debug pipeline ready\n");
    return true;
}

void D3D12Renderer::DrawDebugLines(const vec3* points, uint32_t pointCount, const vec3& color,
                                   const bool depthTest) {
    ID3D12PipelineState* pso = depthTest ? m_debugPSODepth.Get() : m_debugPSO.Get();
    if (!m_currentList || !pso || !points) return; // outside BeginView/EndView
    TonemapCurrentView(); // an overlay: the scene phase ends here
    MarkPass(RenderPass::DebugLines);
    vec3* dst = m_debugLineMapped[m_frameIndex];
    if (!dst) return;

    // Whole segments only, cut to the remaining per-frame budget (debug_line_budget.hpp)
    pointCount = nox::render::DebugLinePointsToDraw(pointCount, m_debugLineUsed, MAX_DEBUG_LINE_VERTS);
    if (pointCount == 0) return;

    memcpy(dst + m_debugLineUsed, points, pointCount * sizeof(vec3));

    D3D12_VERTEX_BUFFER_VIEW vbv = {};
    vbv.BufferLocation = m_debugLineBuffers[m_frameIndex]->GetGPUVirtualAddress() +
                         static_cast<UINT64>(m_debugLineUsed) * sizeof(vec3);
    vbv.SizeInBytes    = pointCount * static_cast<UINT>(sizeof(vec3));
    vbv.StrideInBytes  = sizeof(vec3);

    m_debugLineUsed += pointCount;

    // Points are already in world space, so WVP is just view * projection
    const mat4 vp = Math::MatMul(m_viewMatrix, m_projMatrix);

    m_currentList->SetPipelineState(pso);
    m_currentList->SetGraphicsRootSignature(m_debugRootSig.Get());
    m_currentList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_LINELIST);
    m_currentList->IASetVertexBuffers(0, 1, &vbv);

    m_currentList->SetGraphicsRoot32BitConstants(0, 16, &vp.m[0][0], 0);
    const float colorData[4] = {color.x, color.y, color.z, 0.f};
    m_currentList->SetGraphicsRoot32BitConstants(1, 4, colorData, 0);

    m_currentList->DrawInstanced(pointCount, 1, 0, 0);
}

// ── Debug text pipeline ─────────────────────────────────────────────────────

bool D3D12Renderer::CreateDebugTextPipeline() {
    // One instance per glyph (or shadow); the 4 corners of its quad come from
    // SV_VertexID as a triangle strip. The anchor is projected, snapped to a
    // whole pixel, and the glyph's pixel rectangle added in pixels, so every
    // pixel of the label has the anchor's depth and the atlas texels land
    // exactly on screen pixels (point sampling, never scaled: sharp).
    static const char* k_src = R"hlsl(
cbuffer Text : register(b0) {
    row_major float4x4 gViewProj;
    float3 gCamPos;
    float  gBias;      // world units towards the camera
    float2 gViewport;  // pixels
    float2 gPad;
};
Texture2D<float> gAtlas : register(t0);
SamplerState     gPoint : register(s0);

struct Glyph {
    float3 anchor : ANCHOR;
    float3 color  : COLOR;
    float4 rect   : RECT;    // x0, y0, x1, y1 in pixels from the anchor, y down
    float4 uv     : UVRECT;  // u0, v0, u1, v1
};
struct V2P {
    float4 pos   : SV_POSITION;
    float2 uv    : TEXCOORD0;
    float3 color : COLOR;
};

V2P VSText(uint id : SV_VertexID, Glyph g) {
    V2P o;
    const float2 corner = float2(id & 1, id >> 1); // strip: (0,0) (1,0) (0,1) (1,1)
    o.uv    = lerp(g.uv.xy, g.uv.zw, corner);
    o.color = g.color;

    // Pulled a little towards the camera: a label on a surface stays in front of it
    const float3 toCam = gCamPos - g.anchor;
    const float  dist  = length(toCam);
    const float3 a     = dist > 1e-4 ? g.anchor + toCam * (min(gBias, dist * 0.5) / dist) : g.anchor;

    const float4 clip = mul(float4(a, 1.0), gViewProj);
    if (clip.w <= 1e-5) { // behind the camera: outside the clip volume, nothing drawn
        o.pos = float4(0.0, 0.0, -1.0, 1.0);
        return o;
    }

    const float2 ndc   = clip.xy / clip.w;
    float2       pixel = floor(float2(ndc.x * 0.5 + 0.5, 0.5 - ndc.y * 0.5) * gViewport + 0.5);
    pixel += lerp(g.rect.xy, g.rect.zw, corner);

    const float2 outNdc = float2(pixel.x / gViewport.x * 2.0 - 1.0, 1.0 - pixel.y / gViewport.y * 2.0);
    o.pos = float4(outNdc * clip.w, clip.z, clip.w);
    return o;
}

float4 PSText(V2P i) : SV_TARGET {
    const float coverage = gAtlas.Sample(gPoint, i.uv);
    if (coverage <= 0.0) discard;
    return float4(i.color, coverage);
}
)hlsl";

    ComPtr<ID3DBlob> vs, ps, err;
    if (FAILED(D3DCompile(k_src, strlen(k_src), "debug_text", nullptr, nullptr, "VSText", "vs_5_0",
                          kShaderCompileFlags, 0, &vs, &err)) ||
        FAILED(D3DCompile(k_src, strlen(k_src), "debug_text", nullptr, nullptr, "PSText", "ps_5_0",
                          kShaderCompileFlags, 0, &ps, &err))) {
        if (err) printf("Renderer: debug text shader error: %s\n", static_cast<char*>(err->GetBufferPointer()));
        return false;
    }

    // Slot 0: 24 root constants — viewProj(16) + camPos(3) + bias(1) + viewport(2) + pad(2), vertex
    // Slot 1: the atlas SRV (t0), pixel. Point-clamp static sampler at s0
    D3D12_DESCRIPTOR_RANGE range = {};
    range.RangeType          = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    range.NumDescriptors     = 1;
    range.BaseShaderRegister = 0;

    D3D12_ROOT_PARAMETER params[2] = {};
    params[0].ParameterType            = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    params[0].Constants.ShaderRegister = 0;
    params[0].Constants.Num32BitValues = 24;
    params[0].ShaderVisibility         = D3D12_SHADER_VISIBILITY_VERTEX;
    params[1].ParameterType                       = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    params[1].DescriptorTable.NumDescriptorRanges = 1;
    params[1].DescriptorTable.pDescriptorRanges   = &range;
    params[1].ShaderVisibility                    = D3D12_SHADER_VISIBILITY_PIXEL;

    D3D12_STATIC_SAMPLER_DESC sampler = {};
    sampler.Filter           = D3D12_FILTER_MIN_MAG_MIP_POINT;
    sampler.AddressU         = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    sampler.AddressV         = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    sampler.AddressW         = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    sampler.MaxAnisotropy    = 1;
    sampler.ComparisonFunc   = D3D12_COMPARISON_FUNC_ALWAYS;
    sampler.MaxLOD           = D3D12_FLOAT32_MAX;
    sampler.ShaderRegister   = 0;
    sampler.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

    D3D12_ROOT_SIGNATURE_DESC rs = {};
    rs.NumParameters     = 2;
    rs.pParameters       = params;
    rs.NumStaticSamplers = 1;
    rs.pStaticSamplers   = &sampler;
    rs.Flags             = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;

    ComPtr<ID3DBlob> rs_blob;
    if (FAILED(D3D12SerializeRootSignature(&rs, D3D_ROOT_SIGNATURE_VERSION_1, &rs_blob, &err))) {
        if (err) printf("Renderer: debug text RS error: %s\n", static_cast<char*>(err->GetBufferPointer()));
        return false;
    }
    if (FAILED(m_device->CreateRootSignature(0, rs_blob->GetBufferPointer(), rs_blob->GetBufferSize(),
                                             IID_PPV_ARGS(&m_debugTextRootSig))))
        return false;

    // Per-instance data only: DebugTextInstance
    static_assert(sizeof(DebugTextInstance) == 14 * sizeof(float), "DebugTextInstance must match the input layout");
    D3D12_INPUT_ELEMENT_DESC layout[] = {
        {"ANCHOR", 0, DXGI_FORMAT_R32G32B32_FLOAT,    0,  0, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1},
        {"COLOR",  0, DXGI_FORMAT_R32G32B32_FLOAT,    0, 12, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1},
        {"RECT",   0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 24, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1},
        {"UVRECT", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 40, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1},
    };

    D3D12_GRAPHICS_PIPELINE_STATE_DESC pso = {};
    pso.pRootSignature        = m_debugTextRootSig.Get();
    pso.VS                    = {vs->GetBufferPointer(), vs->GetBufferSize()};
    pso.PS                    = {ps->GetBufferPointer(), ps->GetBufferSize()};
    pso.InputLayout           = {layout, _countof(layout)};
    pso.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    pso.NumRenderTargets      = 1;
    pso.RTVFormats[0]         = DXGI_FORMAT_R8G8B8A8_UNORM;
    pso.DSVFormat             = DXGI_FORMAT_D32_FLOAT;
    pso.SampleMask            = UINT_MAX;
    pso.SampleDesc            = {1, 0};
    pso.RasterizerState.FillMode        = D3D12_FILL_MODE_SOLID;
    pso.RasterizerState.CullMode        = D3D12_CULL_MODE_NONE;
    pso.RasterizerState.DepthClipEnable = TRUE;

    D3D12_RENDER_TARGET_BLEND_DESC& blend = pso.BlendState.RenderTarget[0];
    blend.BlendEnable           = TRUE;
    blend.SrcBlend              = D3D12_BLEND_SRC_ALPHA;
    blend.DestBlend             = D3D12_BLEND_INV_SRC_ALPHA;
    blend.BlendOp               = D3D12_BLEND_OP_ADD;
    blend.SrcBlendAlpha         = D3D12_BLEND_ONE;
    blend.DestBlendAlpha        = D3D12_BLEND_INV_SRC_ALPHA;
    blend.BlendOpAlpha          = D3D12_BLEND_OP_ADD;
    blend.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;

    // Depth off — always visible
    pso.DepthStencilState.DepthEnable    = FALSE;
    pso.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
    if (FAILED(m_device->CreateGraphicsPipelineState(&pso, IID_PPV_ARGS(&m_debugTextPSO)))) {
        printf("Renderer: debug text PSO creation failed\n");
        return false;
    }

    // Depth tested, no depth write: hidden behind meshes, never hides anything
    pso.DepthStencilState.DepthEnable    = TRUE;
    pso.DepthStencilState.DepthFunc      = D3D12_COMPARISON_FUNC_LESS_EQUAL;
    pso.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
    if (FAILED(m_device->CreateGraphicsPipelineState(&pso, IID_PPV_ARGS(&m_debugTextPSODepth)))) {
        printf("Renderer: depth-tested debug text PSO creation failed\n");
        return false;
    }

    // ── Instance buffers: a glyph and its shadow per budget slot ───────────
    D3D12_HEAP_PROPERTIES upload_heap = {};
    upload_heap.Type = D3D12_HEAP_TYPE_UPLOAD;

    D3D12_RESOURCE_DESC desc = {};
    desc.Dimension        = D3D12_RESOURCE_DIMENSION_BUFFER;
    desc.Width            = static_cast<UINT64>(MAX_DEBUG_TEXT_GLYPHS) * 2 * sizeof(DebugTextInstance);
    desc.Height           = 1;
    desc.DepthOrArraySize = 1;
    desc.MipLevels        = 1;
    desc.SampleDesc       = {1, 0};
    desc.Layout           = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

    for (uint32_t i = 0; i < FRAME_COUNT; ++i) {
        if (FAILED(m_device->CreateCommittedResource(&upload_heap, D3D12_HEAP_FLAG_NONE, &desc,
                                                     D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                                     IID_PPV_ARGS(&m_debugTextBuffers[i])))) {
            printf("Renderer: debug text buffer creation failed\n");
            return false;
        }
        m_debugTextBuffers[i]->SetName(L"DebugTextBuffer");

        void* mapped = nullptr;
        const D3D12_RANGE read_range = {0, 0}; // CPU never reads it back
        if (FAILED(m_debugTextBuffers[i]->Map(0, &read_range, &mapped))) {
            printf("Renderer: debug text buffer map failed\n");
            return false;
        }
        m_debugTextMapped[i] = static_cast<DebugTextInstance*>(mapped);
    }

    printf("Renderer: debug text pipeline ready\n");
    return true;
}

bool D3D12Renderer::BakeDebugTextAtlas() {
    namespace dt = nox::debugtext;
    if (m_debugFontMissing) return false;

    if (m_debugFontFile.empty()) {
        const std::wstring path = PathNextToRenderer(kDebugFontFileName);
        if (!ReadFileW(path, m_debugFontFile)) {
            printf("Renderer: debug font %ls not found - debug text is off\n", path.c_str());
            m_debugFontMissing = true;
            return false;
        }
    }

    const float     pixelSize = std::floor(kDebugTextBaseSize * m_debugTextScale + 0.5f);
    dt::DebugFont   font;
    dt::DebugAtlas  atlas;
    if (!dt::BakeDebugFont(m_debugFontFile.data(), m_debugFontFile.size(), pixelSize, font, atlas)) {
        printf("Renderer: debug font could not be baked at %.0f px - debug text is off\n", pixelSize);
        m_debugFont = {};
        m_debugTextAtlas.Reset();
        return false;
    }

    ComPtr<ID3D12Resource> texture =
        UploadTexture2D(atlas.pixels.data(), atlas.width, atlas.height, DXGI_FORMAT_R8_UNORM, 1);
    if (!texture) {
        printf("Renderer: debug font atlas upload failed - debug text is off\n");
        m_debugFont = {};
        m_debugTextAtlas.Reset();
        return false;
    }

    D3D12_CPU_DESCRIPTOR_HANDLE srv = m_srvHeap->GetCPUDescriptorHandleForHeapStart();
    srv.ptr += static_cast<SIZE_T>(DEBUG_TEXT_ATLAS_SLOT) * m_srvDescriptorSize;

    D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
    srvDesc.Format                  = DXGI_FORMAT_R8_UNORM;
    srvDesc.ViewDimension           = D3D12_SRV_DIMENSION_TEXTURE2D;
    srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    srvDesc.Texture2D.MipLevels     = 1;
    m_device->CreateShaderResourceView(texture.Get(), &srvDesc, srv);

    m_debugTextAtlas = std::move(texture);
    m_debugFont      = font;
    printf("Renderer: debug text at %.0f px, atlas %ux%u\n", pixelSize, atlas.width, atlas.height);
    return true;
}

void D3D12Renderer::SetDebugTextScale(float scale) {
    if (!(scale >= kDebugTextMinScale)) scale = kDebugTextMinScale; // NaN too
    if (scale > kDebugTextMaxScale) scale = kDebugTextMaxScale;
    if (std::fabs(scale - m_debugTextScale) < 1e-3f) return;
    if (m_frameInFlight) {
        printf("Renderer: SetDebugTextScale called between BeginFrame and EndFrame - ignored\n");
        return;
    }

    m_debugTextScale = scale;
    // Before Init (or without the pipeline) the scale is only stored: Init bakes with it
    if (!m_device || !m_debugTextPSO || !m_srvHeap) return;

    WaitForGPU(); // the old atlas may still be sampled by the last frame
    BakeDebugTextAtlas();
}

void D3D12Renderer::DrawDebugText(const vec3& anchor, const char* text, const vec3& color, const bool depthTest) {
    namespace dt = nox::debugtext;
    ID3D12PipelineState* pso = depthTest ? m_debugTextPSODepth.Get() : m_debugTextPSO.Get();
    if (!m_currentList || !pso || !text || !m_debugFont.IsValid() || !m_debugTextAtlas) return;
    TonemapCurrentView(); // an overlay: the scene phase ends here
    MarkPass(RenderPass::DebugText);
    DebugTextInstance* dst = m_debugTextMapped[m_frameIndex];
    if (!dst) return;

    // The whole label or nothing: LayoutDebugText drops it if it doesn't fit
    const uint32_t       remaining = MAX_DEBUG_TEXT_GLYPHS - m_debugTextGlyphs;
    dt::DebugGlyphQuad   quads[dt::kMaxTextLength];
    const uint32_t count = dt::LayoutDebugText(m_debugFont, text, quads,
                                               remaining < dt::kMaxTextLength ? remaining : dt::kMaxTextLength);
    if (count == 0) return;

    // Shadows first (1 px right and down, black), then the glyphs over them
    const uint32_t     first = m_debugTextGlyphs * 2;
    DebugTextInstance* out   = dst + first;
    for (uint32_t i = 0; i < count; ++i) {
        const dt::DebugGlyphQuad& q = quads[i];
        DebugTextInstance glyph = {
            {anchor.x, anchor.y, anchor.z},
            {color.x, color.y, color.z},
            {q.x0, q.y0, q.x1, q.y1},
            {q.u0, q.v0, q.u1, q.v1},
        };
        DebugTextInstance shadow = glyph;
        shadow.color[0] = shadow.color[1] = shadow.color[2] = 0.f;
        shadow.rect[0] += 1.f;
        shadow.rect[1] += 1.f;
        shadow.rect[2] += 1.f;
        shadow.rect[3] += 1.f;
        out[i]         = shadow;
        out[count + i] = glyph;
    }
    m_debugTextGlyphs += count;

    D3D12_VERTEX_BUFFER_VIEW vbv = {};
    vbv.BufferLocation = m_debugTextBuffers[m_frameIndex]->GetGPUVirtualAddress() +
                         static_cast<UINT64>(first) * sizeof(DebugTextInstance);
    vbv.SizeInBytes    = count * 2 * static_cast<UINT>(sizeof(DebugTextInstance));
    vbv.StrideInBytes  = sizeof(DebugTextInstance);

    // Camera position: the translation row of the inverse view matrix (row-major)
    const mat4       vp      = Math::MatMul(m_viewMatrix, m_projMatrix);
    const mat4       invView = Math::Inverse(m_viewMatrix);
    const RenderView& v      = m_views[m_currentView];
    float constants[24] = {};
    memcpy(constants, vp.m, sizeof(vp.m)); // the whole 4x4 (16 floats)
    constants[16] = invView.m[3][0];
    constants[17] = invView.m[3][1];
    constants[18] = invView.m[3][2];
    constants[19] = kDebugTextDepthBias;
    constants[20] = static_cast<float>(v.width);
    constants[21] = static_cast<float>(v.height);

    D3D12_GPU_DESCRIPTOR_HANDLE atlasSrv = m_srvHeap->GetGPUDescriptorHandleForHeapStart();
    atlasSrv.ptr += static_cast<UINT64>(DEBUG_TEXT_ATLAS_SLOT) * m_srvDescriptorSize;

    m_currentList->SetPipelineState(pso);
    m_currentList->SetGraphicsRootSignature(m_debugTextRootSig.Get());
    ID3D12DescriptorHeap* heaps[] = {m_srvHeap.Get()};
    m_currentList->SetDescriptorHeaps(1, heaps);
    m_currentList->SetGraphicsRootDescriptorTable(1, atlasSrv);
    m_currentList->SetGraphicsRoot32BitConstants(0, 24, constants, 0);
    m_currentList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    m_currentList->IASetVertexBuffers(0, 1, &vbv);
    m_currentList->DrawInstanced(4, count * 2, 0, 0);
}