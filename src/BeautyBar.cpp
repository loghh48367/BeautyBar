// ============================================================================
// TaskbarBeautifier.cpp
// Windows 任务栏 Dock 悬浮胶囊美化程序（纯绿色单文件版，零进程注入）
// ============================================================================

#ifndef NOMINMAX
#define NOMINMAX
#endif

#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#ifndef NTDDI_VERSION
#define NTDDI_VERSION 0x0A000004
#endif

#include <windows.h>
#include <dwmapi.h>
#include <gdiplus.h>
#include <mmsystem.h>
#include <shellapi.h>
#include <shlobj.h>
#include <sddl.h>
#include <taskschd.h>
#include <UIAutomation.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#ifdef _MSC_VER
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "uiautomationcore.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "oleaut32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "winmm.lib")
#endif

template <typename T>
class ComPtr {
public:
    ComPtr() noexcept = default;
    ~ComPtr() { Reset(); }

    ComPtr(const ComPtr&) = delete;
    ComPtr& operator=(const ComPtr&) = delete;

    ComPtr(ComPtr&& other) noexcept : ptr_(other.ptr_) {
        other.ptr_ = nullptr;
    }
    ComPtr& operator=(ComPtr&& other) noexcept {
        if (this != &other) {
            Reset();
            ptr_ = other.ptr_;
            other.ptr_ = nullptr;
        }
        return *this;
    }

    T* Get() const noexcept { return ptr_; }
    T** GetAddressOf() noexcept { return &ptr_; }
    T** ReleaseAndGetAddressOf() noexcept {
        Reset();
        return &ptr_;
    }

    void Reset() noexcept {
        if (ptr_) {
            ptr_->Release();
            ptr_ = nullptr;
        }
    }

    T* operator->() const noexcept { return ptr_; }
    explicit operator bool() const noexcept { return ptr_ != nullptr; }

private:
    T* ptr_ = nullptr;
};

// ============================================================================
// 【核心可调参数区】—— 所有像素尺寸均为 96 DPI (100% 缩放) 基准值，自动按屏幕 DPI 缩放
// ============================================================================
struct TransitionConfig {
    // ------------------------------------------------------------------------
    // 【参数位置：左右留白像素】
    // 精确对齐最左侧与最右侧可见图标后，统一增加的对称安全留白 (px)
    // ------------------------------------------------------------------------
    float islandPaddingLeft  = 8.0f;
    float islandPaddingRight = 8.0f;

    // ------------------------------------------------------------------------
    // 【参数位置：Dock 圆角半径与上下悬浮留白】
    // 应用区四角圆角；右侧状态栏左侧双圆角、右侧贴合屏幕边缘
    // ------------------------------------------------------------------------
    float dockCornerRadius   = 8.0f;  // Dock 圆角半径 (px)，与 Windows 11 原生 8px 圆角一致
    float dockMarginTop      = 2.0f;  // 顶部悬浮留白 (px)
    float dockMarginBottom   = 2.0f;  // 底部悬浮留白 (px)，保留 Win11 底部运行指示条

    // 相邻图标聚类合并阈值 (px)
    float clusterMergeGap    = 52.0f;

    // 贴边吸附容差 (px)：状态栏右侧距离屏幕右边缘小于此值时贴齐屏幕右边缘
    float screenEdgeSnapPx   = 14.0f;

    // ------------------------------------------------------------------------
    // 【参数位置：防抖与单向防反弹参数】
    // ------------------------------------------------------------------------
    UINT trayStabilityMs      = 120; // 右侧状态栏独立防抖确认时长 (ms)
    UINT reversalLockWindowMs = 750; // 应用区关闭/打开后反向锁定窗口 (ms)，完整覆盖 Win11 动画周期
    UINT reversalConfirmMs    = 180; // 锁定期内反方向变化需连续稳定保持的时长 (ms)

    // ------------------------------------------------------------------------
    // 【参数位置：系统动画时间轴基准】
    // 程序会自动读取 Windows SPI_GETCLIENTAREAANIMATION 动画开关与 DWM 刷新率；
    // 开启系统动画时按 Win11 原生 Fluent 位移曲线 cubic-bezier(0.33, 0.00, 0.15, 1.00) 推进
    // ------------------------------------------------------------------------
    UINT  phase1DurationMs  = 220; // 第一阶段退出/收缩时长 (ms)
    UINT  phase2DurationMs  = 250; // 第二阶段位移动画时长 (ms，严格匹配 Win11 RepositionThemeTransition)
    UINT  middleCloseHoldMs = 220; // 关闭中间图标时等待应用下滑消失的停留时长 (ms)
    UINT  middleCloseSlideMs = 250; // 关闭中间图标时两侧向内收缩时长 (ms，与系统位移同步)
    UINT  openTrackDurationMs = 95;  // 打开应用实时跟随过渡时长 (ms)
    UINT  openExpandDurationMs = 160; // 打开应用时两侧边界联动时长 (ms)
    float bezierX1 = 0.33f;       // Win11 Fluent 曲线控制点 P1.x（柔和起步不抢跑）
    float bezierY1 = 0.00f;       // Win11 Fluent 曲线控制点 P1.y
    float bezierX2 = 0.15f;       // Win11 Fluent 曲线控制点 P2.x（自然减速落位）
    float bezierY2 = 1.00f;       // Win11 Fluent 曲线控制点 P2.y

    bool  enableTaskViewClick = true; // 点击透明空白区域打开任务视图
    int   animSpeedPct        = 100;  // 动画速度百分比 (50~150%，100 为原生基准)

    // 后台 UIA 采集与跟踪参数
    UINT workerCoalesceMs    = 15;
    UINT activeTrackWindowMs = 380;
    UINT activeTrackPollMs   = 25;
    UINT fallbackPollMs      = 4000;

    float ScaledSec(UINT ms) const noexcept {
        const float factor = 100.0f / static_cast<float>(std::clamp(animSpeedPct, 50, 150));
        return (static_cast<float>(ms) * factor) / 1000.0f;
    }
};

static TransitionConfig g_config;

namespace AppIds {
    constexpr UINT IDI_APPICON       = 101;
    constexpr UINT WM_TRAYICON       = WM_APP + 100;
    constexpr UINT WM_UIA_UPDATED    = WM_APP + 101;
    constexpr UINT WM_OPEN_TASKVIEW  = WM_APP + 102;
    constexpr UINT WM_READ_STARTUP   = WM_APP + 103;
    constexpr UINT TIMER_FALLBACK    = 2;
    constexpr UINT TIMER_GLASS_REFRESH = 5;
    constexpr UINT TIMER_ANIMATION   = 3;
    constexpr UINT TIMER_STABILITY   = 4;
    constexpr UINT TRAY_ICON_UID     = 1001;

    constexpr UINT CMD_OPEN_SETTINGS = 2000;
    constexpr UINT CMD_TOGGLE_ENABLE = 2001;
    constexpr UINT CMD_FORCE_REFRESH = 2002;
    constexpr UINT CMD_EXIT          = 2003;
    constexpr UINT CMD_TASKVIEW_CLICK = 2004;
    constexpr UINT CMD_MATERIAL_FIRST = 2010;
    constexpr wchar_t kMutexSingleInstance[] = L"Local\\BeautyBar_SingleInstance";
}

struct HorizontalSpan {
    int left  = 0;
    int right = 0;

    bool operator==(const HorizontalSpan& other) const noexcept {
        return left == other.left && right == other.right;
    }
};

struct AnimatedSpan {
    float left  = 0.0f;
    float right = 0.0f;

    float Center() const noexcept { return (left + right) * 0.5f; }
};

struct TaskbarSnapshot {
    HWND hwnd = nullptr;
    RECT barRect{};
    float dpiScale = 1.0f;

    std::vector<HorizontalSpan> appSpans;  // 左侧/居中应用图标岛屿
    std::vector<HorizontalSpan> traySpans; // 右侧状态栏岛屿
    std::wstring appRightmostId;           // 应用区最右侧图标标识（区分关闭最右侧与关闭中间图标）
};

// 独立状态槽位（应用区与状态栏各持有一份，互不干扰）
struct IslandGroupState {
    std::vector<HorizontalSpan> target;
    std::vector<AnimatedSpan>   start;
    std::vector<AnimatedSpan>   current;
    std::vector<HorizontalSpan> pending;
    ULONGLONG pendingSinceMs  = 0;
    UINT      pendingReqMs    = 120;
    int       pendingHits     = 0;
    bool      hasPending      = false;

    int       lastMoveDir     = 0;
    ULONGLONG lastMoveTickMs  = 0;

    LARGE_INTEGER animStartQpc{};
    float animDurationSec   = 0.167f;
    bool  animating         = false;

    std::vector<HorizontalSpan> phase2Target;
    float phase2DurationSec = 0.250f;
    bool  hasPhase2         = false;
};

// Both layered-window output and screen sampling use top-down 32-bit DIBs.
class PixelBuffer {
public:
    HDC dc = nullptr;
    uint32_t* pixels = nullptr;

    PixelBuffer() = default;
    PixelBuffer(const PixelBuffer&) = delete;
    PixelBuffer& operator=(const PixelBuffer&) = delete;
    ~PixelBuffer() { Reset(); }

    bool Ensure(HDC screen, int width, int height) {
        if (dc && width == width_ && height == height_) return true;
        Reset();
        dc = CreateCompatibleDC(screen);
        if (!dc) return false;
        BITMAPINFO info{};
        info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth = width;
        info.bmiHeader.biHeight = -height;
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        info.bmiHeader.biCompression = BI_RGB;
        void* raw = nullptr;
        bitmap_ = CreateDIBSection(screen, &info, DIB_RGB_COLORS, &raw, nullptr, 0);
        original_ = bitmap_ ? SelectObject(dc, bitmap_) : nullptr;
        if (!raw || !original_ || original_ == HGDI_ERROR) {
            Reset();
            return false;
        }
        pixels = static_cast<uint32_t*>(raw);
        width_ = width;
        height_ = height;
        return true;
    }

private:
    void Reset() {
        if (original_ && original_ != HGDI_ERROR) SelectObject(dc, original_);
        if (bitmap_) DeleteObject(bitmap_);
        if (dc) DeleteDC(dc);
        dc = nullptr;
        bitmap_ = nullptr;
        original_ = nullptr;
        pixels = nullptr;
        width_ = height_ = 0;
    }

    HBITMAP bitmap_ = nullptr;
    HGDIOBJ original_ = nullptr;
    int width_ = 0;
    int height_ = 0;
};

// The renderer measures neighboring content. The COM worker applies tint below the icons.
struct BackdropRange {
    float darkest = 0.0f;
    float brightest = 1.0f;
};
static std::mutex g_backdropRangeMutex;
static std::unordered_map<HWND, BackdropRange> g_backdropRanges;

struct TaskbarCache {
    RECT barRect{};
    float dpiScale = 1.0f;

    IslandGroupState app;  // 应用区独立状态机
    IslandGroupState tray; // 右侧状态栏独立状态机

    std::vector<HorizontalSpan> lastAppliedRgnSpans;
    std::wstring lastAppRightmostId;

    bool initialized = false;
    bool isFullscreen = false;
    bool shellSurfaceActive = false;
    std::vector<AnimatedSpan> renderSpans;
    std::vector<HorizontalSpan> roundedSpans;
    float opticalProgress = 0.0f;
    ULONGLONG lastPresentedMs = 0;


    HWND    backdropHwnd = nullptr;
    PixelBuffer backdrop;
    PixelBuffer sampling;
};

// ============================================================================
// Dock 悬浮圆角胶囊几何路径（右侧贴边时保持直角贴合屏幕）
// ============================================================================
static int g_materialMode = 0;
constexpr int kLiquidGlassMaterial = 4;
constexpr int kMicaMaterial = 5;
constexpr int kDewGlassMaterial = 6;

static constexpr const wchar_t* kMaterialNames[] = {
    L"Windows 默认", L"亚克力", L"透明", L"模糊", L"液态玻璃", L"高斯模糊", L"凝露玻璃"
};
static_assert(ARRAYSIZE(kMaterialNames) == kDewGlassMaterial + 1);
static bool ApplyMaterialMode();

static void AppendDockIslandToPath(
    Gdiplus::GraphicsPath& path,
    float L, float R,
    float barW, float dpiScale,
    float yTop, float yBot,
    float radiusInset = 0.0f) {
    const float W = R - L;
    const float H = yBot - yTop;
    if (W < 4.0f || H < 4.0f) return;

    const bool flushLeft  = (L <= 0.5f);
    const bool flushRight = (R >= barW - 0.5f);

    float r = std::max(1.0f, g_config.dockCornerRadius * dpiScale - radiusInset);
    r = std::min(r, H * 0.48f);
    r = std::min(r, W * 0.45f);
    const float d = r * 2.0f;

    path.StartFigure();

    // 1. 顶部边 + 右上角
    if (flushRight) {
        path.AddLine(flushLeft ? L : (L + r), yTop, R, yTop);
        path.AddLine(R, yTop, R, yBot);
    } else {
        path.AddLine(flushLeft ? L : (L + r), yTop, R - r, yTop);
        path.AddArc(R - d, yTop, d, d, 270.0f, 90.0f);
        path.AddLine(R, yTop + r, R, yBot - r);
        path.AddArc(R - d, yBot - d, d, d, 0.0f, 90.0f);
    }

    // 2. 底部边 + 左下角 + 左上角
    if (flushLeft) {
        path.AddLine(flushRight ? R : (R - r), yBot, L, yBot);
        path.AddLine(L, yBot, L, yTop);
    } else {
        path.AddLine(flushRight ? R : (R - r), yBot, L + r, yBot);
        path.AddArc(L, yBot - d, d, d, 90.0f, 90.0f);
        path.AddLine(L, yBot - r, L, yTop + r);
        path.AddArc(L, yTop, d, d, 180.0f, 90.0f);
    }

    path.CloseFigure();
}

// ============================================================================
// 任务栏美化核心控制器
// ============================================================================
class TaskbarBeautifier {
public:
    TaskbarBeautifier() {
        QueryPerformanceFrequency(&m_qpcFreq);
    }

    ~TaskbarBeautifier() {
        Shutdown();
    }

    bool Initialize(HWND msgHwnd, HINSTANCE hInstance) {
        m_msgHwnd = msgHwnd;
        m_hInstance = hInstance;

        m_workerWakeEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (!m_workerWakeEvent) {
            return false;
        }
        m_workerStop.store(false, std::memory_order_release);
        m_workerThread = std::thread(&TaskbarBeautifier::WorkerThreadMain, this);

        RequestAsyncRefresh(true);

        Gdiplus::GdiplusStartupInput gdiInput;
        if (Gdiplus::GdiplusStartup(&m_gdiplusToken, &gdiInput, nullptr) != Gdiplus::Ok) {
            return false;
        }

        RefreshSystemAnimationSettings();

        RegisterBackdropWindowClass();
        InstallWinEventHooks();

        if (g_config.fallbackPollMs > 0) {
            SetTimer(m_msgHwnd, AppIds::TIMER_FALLBACK, g_config.fallbackPollMs, nullptr);
        }

        SetTimer(m_msgHwnd, AppIds::TIMER_GLASS_REFRESH, 100, nullptr);
        return true;
    }

    void Shutdown() {
        if (!m_msgHwnd) return;
        KillTimer(m_msgHwnd, AppIds::TIMER_FALLBACK);
        KillTimer(m_msgHwnd, AppIds::TIMER_GLASS_REFRESH);
        KillTimer(m_msgHwnd, AppIds::TIMER_ANIMATION);
        KillTimer(m_msgHwnd, AppIds::TIMER_STABILITY);
        EndHighResTimerPeriod();

        UninstallWinEventHooks();

        m_workerStop.store(true, std::memory_order_release);
        if (m_workerWakeEvent) {
            SetEvent(m_workerWakeEvent);
        }
        if (m_workerThread.joinable()) {
            m_workerThread.join();
        }
        if (m_workerWakeEvent) {
            CloseHandle(m_workerWakeEvent);
            m_workerWakeEvent = nullptr;
        }

        RestoreAllTaskbars();

        if (m_gdiplusToken != 0) {
            Gdiplus::GdiplusShutdown(m_gdiplusToken);
            m_gdiplusToken = 0;
        }
        m_msgHwnd = nullptr;
    }

    bool IsEnabled() const noexcept { return m_enabled.load(std::memory_order_acquire); }

    void ToggleEnabled() {
        const bool next = !m_enabled.load(std::memory_order_acquire);
        m_enabled.store(next, std::memory_order_release);
        if (next) {
            RequestAsyncRefresh(true);
        } else {
            RestoreAllTaskbars();
        }
    }

    void RefreshThemeState() {
        RefreshSystemAnimationSettings();
        ApplyMaterialMode();
    }

    // 读取 Windows 系统“动画效果”开关与 DWM 合成器真实刷新率
    void RefreshSystemAnimationSettings() {
        BOOL animEnabled = TRUE;
        if (SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &animEnabled, 0)) {
            m_sysAnimEnabled = (animEnabled != FALSE);
        }

        UINT frameMs = 16;
        DWM_TIMING_INFO dti{};
        dti.cbSize = sizeof(DWM_TIMING_INFO);
        if (SUCCEEDED(DwmGetCompositionTimingInfo(nullptr, &dti)) &&
            dti.rateRefresh.uiDenominator > 0 && dti.rateRefresh.uiNumerator > 0) {
            const double hz = static_cast<double>(dti.rateRefresh.uiNumerator) /
                              static_cast<double>(dti.rateRefresh.uiDenominator);
            if (hz >= 30.0 && hz <= 360.0) {
                frameMs = static_cast<UINT>(std::clamp(std::lround(1000.0 / hz), 4L, 16L));
            }
        }
        m_frameIntervalMs = frameMs;
    }

    void OnTaskbarRecreated() {
        UninstallWinEventHooks();
        InstallWinEventHooks();
        if (IsEnabled()) {
            RequestAsyncRefresh(true);
        }
    }

    void RequestAsyncRefresh(bool forceSnap, bool extendTrackWindow = true) {
        if (!IsEnabled()) return;
        if (forceSnap) {
            m_pendingForceSnap.store(true, std::memory_order_release);
        }
        if (extendTrackWindow) {
            m_pendingExtendTrack.store(true, std::memory_order_release);
        }
        if (m_workerWakeEvent) {
            SetEvent(m_workerWakeEvent);
        }
    }

    // 分别更新“应用图标区”和“右侧状态栏区”的状态机（彻底互不干扰）
    void OnUiaSnapshotReady() {
        if (!IsEnabled()) return;

        std::vector<TaskbarSnapshot> snapshots;
        bool forceSnap = false;
        {
            std::lock_guard<std::mutex> lock(m_snapshotMutex);
            if (!m_hasNewSnapshot) return;
            snapshots = std::move(m_latestSnapshots);
            forceSnap = m_latestForceSnap;
            m_hasNewSnapshot = false;
            m_latestForceSnap = false;
        }

        {
            std::lock_guard<std::mutex> lock(m_knownMutex);
            m_knownTaskbars.clear();
            m_knownTaskbars.reserve(snapshots.size());
            for (const auto& s : snapshots) {
                m_knownTaskbars.push_back(s.hwnd);
            }
        }

        for (auto it = m_caches.begin(); it != m_caches.end();) {
            if (!IsWindow(it->first)) {
                DestroyBackdropResources(it->first, it->second);
                it = m_caches.erase(it);
            } else {
                ++it;
            }
        }

        const ULONGLONG now = GetTickCount64();
        bool needAnimationLoop = false;
        bool needStabilityCheck = false;

        for (const auto& snap : snapshots) {
            if (IsTaskbarShellSurface(snap.hwnd)) continue;
            auto& cache = m_caches[snap.hwnd];
            const bool sameRect = EqualRect(&cache.barRect, &snap.barRect) != FALSE;

            const bool dpiChanged = cache.dpiScale != snap.dpiScale;
            cache.barRect = snap.barRect;
            cache.dpiScale = snap.dpiScale;

            if (!cache.initialized || forceSnap || !sameRect || dpiChanged) {
                cache.lastAppliedRgnSpans.clear();
                cache.app.target = snap.appSpans;
                SyncGroupToTarget(cache.app);
                cache.app.hasPending = false;

                cache.tray.target = snap.traySpans;
                SyncGroupToTarget(cache.tray);
                cache.tray.hasPending = false;

                cache.lastAppRightmostId = snap.appRightmostId;

                cache.initialized = true;
                ApplyDockRegion(snap.hwnd, cache);
                continue;
            }

            // 1. 独立处理【应用图标区】：0ms 响应 + 单向防反弹滞回锁
            const int barW = cache.barRect.right - cache.barRect.left;
            const bool rightmostAppChanged =
                !cache.lastAppRightmostId.empty() &&
                !snap.appRightmostId.empty() &&
                (snap.appRightmostId != cache.lastAppRightmostId);
            ProcessAppGroupUpdate(cache.app, snap.appSpans, barW, rightmostAppChanged,
                                  now, needAnimationLoop, needStabilityCheck);
            if (!snap.appRightmostId.empty()) {
                cache.lastAppRightmostId = snap.appRightmostId;
            }

            // 2. 独立处理【右侧状态栏区】：始终 120ms 稳定防抖，绝不受应用区变动影响
            ProcessTrayGroupUpdate(cache.tray, snap.traySpans,
                                   now, needAnimationLoop, needStabilityCheck);

            if (!cache.app.animating && !cache.tray.animating) {
                ApplyDockRegion(snap.hwnd, cache, true);
            }
        }

        if (needStabilityCheck) {
            SetTimer(m_msgHwnd, AppIds::TIMER_STABILITY, 25, nullptr);
        } else {
            KillTimer(m_msgHwnd, AppIds::TIMER_STABILITY);
        }

        if (needAnimationLoop) {
            StartAnimationTimer();
        }
    }

    // 稳定性防抖定时器：绝不盲目提交旧候选，而是唤醒后台线程重新采集一次全新 UIA 确认
    void OnStabilityCheckTick() {
        if (!m_enabled) {
            KillTimer(m_msgHwnd, AppIds::TIMER_STABILITY);
            return;
        }

        bool anyPending = false;
        for (const auto& [hwndTaskbar, cache] : m_caches) {
            if (cache.app.hasPending || cache.tray.hasPending) {
                anyPending = true;
                break;
            }
        }

        if (anyPending) {
            RequestAsyncRefresh(false, false);
        } else {
            KillTimer(m_msgHwnd, AppIds::TIMER_STABILITY);
        }
    }

    void OnGlassRefresh() {
        if (!IsEnabled()) return;
        const HWND foreground = GetForegroundWindow();
        const bool foregroundChanged = foreground != m_lastForeground;
        m_lastForeground = foreground;
        bool shellChanged = false;
        for (auto& [hwnd, cache] : m_caches) {
            if (!IsWindow(hwnd)) continue;
            const bool visible = IsWindowVisible(hwnd);
            const bool active = IsTaskbarShellSurface(hwnd);
            const bool changed = active != cache.shellSurfaceActive;
            cache.shellSurfaceActive = active;
            shellChanged |= changed;
            if (!visible && !active) {
                HideBackdropWindow(cache);
                continue;
            }
            bool regionLost = false;
            if (visible && cache.initialized && !cache.isFullscreen) {
                HRGN region = CreateRectRgn(0, 0, 0, 0);
                if (region) {
                    regionLost = GetWindowRgn(hwnd, region) == ERROR;
                    DeleteObject(region);
                    if (regionLost) cache.lastAppliedRgnSpans.clear();
                }
            }
            const bool justAnimated = (cache.app.animating || cache.tray.animating) &&
                GetTickCount64() - cache.lastPresentedMs < 50;
            if (changed || regionLost || (!justAnimated && (g_materialMode != 0 || IsWindowVisible(cache.backdropHwnd)))) {
                ApplyDockRegion(hwnd, cache);
            }
        }
        if (shellChanged || foregroundChanged) ApplyMaterialMode();
        if (shellChanged) RequestAsyncRefresh(false);
    }

    void OnAnimationTick() {
        if (!m_enabled) {
            StopAnimationTimer();
            return;
        }

        LARGE_INTEGER nowQpc{};
        QueryPerformanceCounter(&nowQpc);
        const double freq = (m_qpcFreq.QuadPart > 0) ? static_cast<double>(m_qpcFreq.QuadPart) : 10000000.0;

        bool anyAnimating = false;

        for (auto& [hwndTaskbar, cache] : m_caches) {
            if (!IsWindow(hwndTaskbar) || !IsWindowVisible(hwndTaskbar)) {
                continue;
            }

            if (!cache.app.animating && !cache.tray.animating && !cache.app.hasPhase2) continue;
            bool barMoving = false;
            auto stepGroup = [&](IslandGroupState& grp) {
                if (!grp.animating) return;

                const size_t count = std::min({ grp.start.size(), grp.current.size(), grp.target.size() });
                if (count == 0 || !m_sysAnimEnabled || grp.animDurationSec <= 0.001f) {
                    SyncGroupToTarget(grp);
                    grp.animating = false;
                    return;
                }

                const float elapsed = static_cast<float>(nowQpc.QuadPart - grp.animStartQpc.QuadPart) /
                                      static_cast<float>(freq);
                const float u = std::clamp(elapsed / grp.animDurationSec, 0.0f, 1.0f);
                if (u >= 1.0f) {
                    SyncGroupToTarget(grp);
                    grp.animating = false;
                    return;
                }
                const float e = EvalFluentBezier(u);

                for (size_t i = 0; i < count; ++i) {
                    const float sL = grp.start[i].left;
                    const float sR = grp.start[i].right;
                    const float tL = static_cast<float>(grp.target[i].left);
                    const float tR = static_cast<float>(grp.target[i].right);
                    grp.current[i].left  = sL + (tL - sL) * e;
                    grp.current[i].right = sR + (tR - sR) * e;
                }

                barMoving = true;
            };

            stepGroup(cache.app);
            stepGroup(cache.tray);

            // 两段式精确时间轴衔接：第一阶段完成即切入第二阶段
            if (cache.app.hasPhase2 && !cache.app.animating) {
                cache.app.pending = std::move(cache.app.phase2Target);
                cache.app.hasPhase2 = false;
                StartGroupTimeline(cache.app, cache.app.phase2DurationSec, nowQpc);
                if (cache.app.animating) barMoving = true;
            }

            ApplyDockRegion(hwndTaskbar, cache, true);

            if (barMoving) {
                anyAnimating = true;
            }
        }

        if (!anyAnimating) {
            StopAnimationTimer();
        }
    }

    void RestoreAllTaskbars() {
        StopAnimationTimer();
        if (m_msgHwnd) {
            KillTimer(m_msgHwnd, AppIds::TIMER_STABILITY);
        }

        for (auto& [hwnd, cache] : m_caches) {
            DestroyBackdropResources(hwnd, cache);
            if (IsWindow(hwnd)) {
                SetWindowRgn(hwnd, nullptr, TRUE);
                RedrawWindow(hwnd, nullptr, nullptr,
                             RDW_INVALIDATE | RDW_UPDATENOW | RDW_ALLCHILDREN);
            }
        }

        std::vector<HWND> taskbars = EnumerateTaskbars();
        for (HWND hwnd : taskbars) {
            if (IsWindow(hwnd)) {
                SetWindowRgn(hwnd, nullptr, TRUE);
                RedrawWindow(hwnd, nullptr, nullptr,
                             RDW_INVALIDATE | RDW_UPDATENOW | RDW_ALLCHILDREN);
            }
        }

        m_caches.clear();
        DwmFlush();
    }

    bool IsTaskbarOrChild(HWND hwnd) {
        if (!hwnd) return false;
        HWND root = GetAncestor(hwnd, GA_ROOT);
        std::lock_guard<std::mutex> lock(m_knownMutex);
        for (HWND tb : m_knownTaskbars) {
            if (hwnd == tb || root == tb) {
                return true;
            }
        }
        return false;
    }

private:
    static constexpr wchar_t kBackdropWndClass[] = L"TaskbarDockBackdropWnd";

    void RegisterBackdropWindowClass() {
        WNDCLASSEXW wc{};
        wc.cbSize        = sizeof(WNDCLASSEXW);
        wc.lpfnWndProc   = DefWindowProcW;
        wc.hInstance     = m_hInstance;
        wc.lpszClassName = kBackdropWndClass;
        RegisterClassExW(&wc);
    }

    static int TotalSpanWidth(const std::vector<HorizontalSpan>& list) {
        int total = 0;
        for (const auto& s : list) {
            total += std::max(0, s.right - s.left);
        }
        return total;
    }

    static bool AreSpansNearlyEqual(
        const std::vector<HorizontalSpan>& a,
        const std::vector<HorizontalSpan>& b,
        int tolerancePx) {
        if (a.size() != b.size()) return false;
        for (size_t i = 0; i < a.size(); ++i) {
            if (std::abs(a[i].left - b[i].left) > tolerancePx ||
                std::abs(a[i].right - b[i].right) > tolerancePx) {
                return false;
            }
        }
        return true;
    }

    static void AlignCurrentSpansToTargets(
        std::vector<AnimatedSpan>& current,
        const std::vector<HorizontalSpan>& targets) {
        if (current.size() == targets.size()) return;

        std::vector<AnimatedSpan> aligned;
        aligned.reserve(targets.size());
        for (const auto& t : targets) {
            const float tCenter = (t.left + t.right) * 0.5f;
            if (current.empty()) {
                aligned.push_back({ static_cast<float>(t.left), static_cast<float>(t.right) });
                continue;
            }
            auto bestIt = std::min_element(
                current.begin(), current.end(),
                [tCenter](const AnimatedSpan& a, const AnimatedSpan& b) {
                    return std::fabs(a.Center() - tCenter) < std::fabs(b.Center() - tCenter);
                });
            if (std::fabs(bestIt->Center() - tCenter) > 200.0f) {
                aligned.push_back({ static_cast<float>(t.left), static_cast<float>(t.right) });
            } else {
                aligned.push_back(*bestIt);
            }
        }
        current = std::move(aligned);
    }

    // 流体变速三次贝塞尔缓动曲线: cubic-bezier(bezierX1, bezierY1, bezierX2, bezierY2)
    static float EvalFluentBezier(float x) {
        if (x <= 0.0f) return 0.0f;
        if (x >= 1.0f) return 1.0f;
        const float x1 = g_config.bezierX1;
        const float y1 = g_config.bezierY1;
        const float x2 = g_config.bezierX2;
        const float y2 = g_config.bezierY2;
        auto sampleX = [&](float t) {
            const float inv = 1.0f - t;
            return 3.0f * inv * inv * t * x1 + 3.0f * inv * t * t * x2 + t * t * t;
        };
        auto sampleDX = [&](float t) {
            const float inv = 1.0f - t;
            return 3.0f * inv * inv * x1 + 6.0f * inv * t * (x2 - x1) + 3.0f * t * t * (1.0f - x2);
        };
        float t = x;
        for (int i = 0; i < 6; ++i) {
            const float err = sampleX(t) - x;
            if (std::fabs(err) < 1e-4f) break;
            const float dx = sampleDX(t);
            if (std::fabs(dx) < 1e-5f) break;
            t = std::clamp(t - err / dx, 0.0f, 1.0f);
        }
        const float inv = 1.0f - t;
        return 3.0f * inv * inv * t * y1 + 3.0f * inv * t * t * y2 + t * t * t;
    }

    static void SyncGroupToTarget(IslandGroupState& grp) {
        grp.current.clear();
        grp.current.reserve(grp.target.size());
        for (const auto& t : grp.target) {
            grp.current.push_back({ static_cast<float>(t.left), static_cast<float>(t.right) });
        }
    }

    void StartGroupTimeline(IslandGroupState& grp, float durationSec, const LARGE_INTEGER& nowQpc) const {
        AlignCurrentSpansToTargets(grp.current, grp.pending);
        grp.target = grp.pending;
        grp.hasPending = false;
        grp.pendingHits = 0;

        if (!m_sysAnimEnabled || durationSec <= 0.001f) {
            SyncGroupToTarget(grp);
            grp.animating = false;
            return;
        }

        grp.start = grp.current;
        grp.animStartQpc = nowQpc;
        grp.animDurationSec = durationSec;
        grp.animating = true;
    }

    void CommitGroupPending(IslandGroupState& grp, float durationSec = 0.0f) const {
        LARGE_INTEGER nowQpc{};
        QueryPerformanceCounter(&nowQpc);
        const float dur = (durationSec > 0.0f) ? durationSec : g_config.ScaledSec(g_config.phase2DurationMs);
        StartGroupTimeline(grp, dur, nowQpc);
    }

    void ProcessAppGroupUpdate(
        IslandGroupState& grp,
        const std::vector<HorizontalSpan>& newSpans,
        int barW,
        bool rightmostAppChanged,
        ULONGLONG now,
        bool& needAnim,
        bool& needStability) {
        if (AreSpansNearlyEqual(newSpans, grp.target, 1)) {
            grp.hasPending = false;
            grp.pendingHits = 0;
            return;
        }

        // 正在执行两段式第一阶段动画时，忽略指向同一 phase2Target 的重复 UIA 复查，
        // 避免 25ms 后的轮询打断第一阶段（如关闭时提前移动左边界）
        if (grp.hasPhase2 && AreSpansNearlyEqual(newSpans, grp.phase2Target, 2)) {
            grp.hasPending = false;
            grp.pendingHits = 0;
            return;
        }

        // 居中任务栏过滤：Windows XAML 在打开/关闭动画期间会产生偏心的中间 UIA 毛刺帧，
        // 只有严格关于任务栏中心 (barW/2) 对称的坐标才是真正稳定可靠的图标区布局。
        if (barW > 0 && newSpans.size() == 1 && grp.target.size() == 1) {
            const bool useP2Ref = (grp.hasPhase2 && grp.phase2Target.size() == 1);
            const int refL = useP2Ref ? grp.phase2Target[0].left  : grp.target[0].left;
            const int refR = useP2Ref ? grp.phase2Target[0].right : grp.target[0].right;
            const bool isCenteredDock = (refL > static_cast<int>(barW * 0.08f) && std::abs((refL + refR) - barW) <= 10);
            if (isCenteredDock) {
                const int newL = newSpans[0].left;
                const int newR = newSpans[0].right;
                const int refW = refR - refL;
                const int curW = newR - newL;
                // 关闭两段式进行中或关闭后 500ms 锁定窗口内，禁止将中间图标补位毛刺（如 [1013,1896]）误判为打开应用
                const bool inCloseLock =
                    grp.hasPhase2 ||
                    (grp.lastMoveDir < 0 && (now - grp.lastMoveTickMs < g_config.reversalLockWindowMs));
                // Wait for both sides of an off-center opening snapshot to move.
                const bool isOpeningMove = !inCloseLock && curW > refW + 2 &&
                    newL < refL - 1 && newR > refR + 1;
                if (grp.lastMoveDir > 0 && now - grp.lastMoveTickMs < 160 &&
                    newR < refR && curW >= refW) {
                    grp.hasPending = false;
                    grp.pendingHits = 0;
                    return;
                }
                if (!isOpeningMove && std::abs((newL + newR) - barW) > 2) {
                    grp.hasPending = false;
                    grp.pendingHits = 0;
                    return;
                }
            }
        }

        const int oldW   = TotalSpanWidth(grp.target);
        const int newW   = TotalSpanWidth(newSpans);
        const int newDir = (newW < oldW) ? -1 : ((newW > oldW) ? 1 : 0);

        const bool inLockWindow = (grp.lastMoveDir != 0) &&
                                  (now - grp.lastMoveTickMs < g_config.reversalLockWindowMs);
        const bool isReversal   = inLockWindow && (newDir != 0) && (newDir != grp.lastMoveDir);

        if (!isReversal) {
            if (newSpans.size() == 1 && grp.target.size() == 1) {
                const int oldL = grp.target[0].left;
                const int oldR = grp.target[0].right;
                const int newL = newSpans[0].left;
                const int newR = newSpans[0].right;

                // 关闭应用两段式：
                // 1) 关闭最右侧图标（如 QQ）：先锁左边界将右边界精准缩至 newR，再将左边界右移至 newL
                // 2) 关闭中间图标（如微信，右侧仍有 QQ）：先保持 [oldL, oldR] 等待中间图标关闭，再两侧同时向内收缩至 newSpans
                if (newDir < 0 && newL > oldL + 2 && newR < oldR - 2) {
                    if (rightmostAppChanged) {
                        grp.pending = { { oldL, newR } };
                        CommitGroupPending(grp, g_config.ScaledSec(g_config.phase1DurationMs));
                        grp.phase2DurationSec = g_config.ScaledSec(g_config.phase2DurationMs);
                    } else {
                        grp.pending = { { oldL, oldR } };
                        CommitGroupPending(grp, g_config.ScaledSec(g_config.middleCloseHoldMs));
                        grp.phase2DurationSec = g_config.ScaledSec(g_config.middleCloseSlideMs);
                    }
                    grp.phase2Target = newSpans;
                    grp.hasPhase2 = m_sysAnimEnabled;
                    grp.lastMoveDir = newDir;
                    grp.lastMoveTickMs = now;
                    needAnim |= grp.animating;
                    if (!m_sysAnimEnabled) {
                        grp.pending = newSpans;
                        CommitGroupPending(grp, 0.0f);
                    }
                    return;
                }

                // 打开应用时，两侧边界使用同一条时间轴向最终位置移动。
                if (newDir > 0 && newL < oldL - 2 && newR > oldR + 2) {
                    grp.hasPhase2 = false;
                    grp.pending = newSpans;
                    CommitGroupPending(grp, g_config.ScaledSec(g_config.openExpandDurationMs));
                    grp.lastMoveDir = newDir;
                    grp.lastMoveTickMs = now;
                    needAnim |= grp.animating;
                    return;
                }
            }

            grp.hasPhase2 = false;
            grp.pending = newSpans;
            CommitGroupPending(grp, newDir > 0 ? g_config.ScaledSec(g_config.openTrackDurationMs) : 0.0f);
            if (newDir != 0) {
                grp.lastMoveDir = newDir;
                grp.lastMoveTickMs = now;
            }
            needAnim = true;
        } else {
            if (!grp.hasPending || !AreSpansNearlyEqual(newSpans, grp.pending, 2)) {
                grp.pending = newSpans;
                grp.pendingSinceMs = now;
                grp.pendingReqMs = g_config.reversalConfirmMs;
                grp.pendingHits = 1;
                grp.hasPending = true;
                needStability = true;
            } else {
                grp.pending = newSpans;
                grp.pendingHits++;
                if (grp.pendingHits >= 2 && (now - grp.pendingSinceMs >= grp.pendingReqMs)) {
                    CommitGroupPending(grp);
                    grp.lastMoveDir = newDir;
                    grp.lastMoveTickMs = now;
                    needAnim = true;
                } else {
                    needStability = true;
                }
            }
        }
    }

    void ProcessTrayGroupUpdate(
        IslandGroupState& grp,
        const std::vector<HorizontalSpan>& newSpans,
        ULONGLONG now,
        bool& needAnim,
        bool& needStability) {
        if (AreSpansNearlyEqual(newSpans, grp.target, 1)) {
            grp.hasPending = false;
            grp.pendingHits = 0;
            return;
        }

        if (!grp.hasPending || !AreSpansNearlyEqual(newSpans, grp.pending, 2)) {
            grp.pending = newSpans;
            grp.pendingSinceMs = now;
            grp.pendingReqMs = g_config.trayStabilityMs;
            grp.pendingHits = 1;
            grp.hasPending = true;
            needStability = true;
        } else {
            grp.pending = newSpans;
            grp.pendingHits++;
            if (grp.pendingHits >= 2 && (now - grp.pendingSinceMs >= grp.pendingReqMs)) {
                CommitGroupPending(grp);
                needAnim = true;
            } else {
                needStability = true;
            }
        }
    }

    void BeginHighResTimerPeriod() {
        if (!m_highResTimerActive) {
            timeBeginPeriod(1);
            m_highResTimerActive = true;
        }
    }

    void EndHighResTimerPeriod() {
        if (m_highResTimerActive) {
            timeEndPeriod(1);
            m_highResTimerActive = false;
        }
    }

    void StartAnimationTimer() {
        if (!m_animTimerRunning && m_msgHwnd) {
            BeginHighResTimerPeriod();
            SetTimer(m_msgHwnd, AppIds::TIMER_ANIMATION, m_frameIntervalMs, nullptr);
            m_animTimerRunning = true;
        }
    }

    void StopAnimationTimer() {
        if (m_animTimerRunning && m_msgHwnd) {
            KillTimer(m_msgHwnd, AppIds::TIMER_ANIMATION);
            m_animTimerRunning = false;
        }
        EndHighResTimerPeriod();
    }

    static std::vector<HWND> EnumerateTaskbars() {
        std::vector<HWND> result;
        if (HWND primary = FindWindowW(L"Shell_TrayWnd", nullptr); primary != nullptr) {
            result.push_back(primary);
        }
        HWND secondary = nullptr;
        while ((secondary = FindWindowExW(nullptr, secondary, L"Shell_SecondaryTrayWnd", nullptr)) != nullptr) {
            result.push_back(secondary);
        }
        return result;
    }

    static UINT QueryWindowDpi(HWND hwnd) {
        using GetDpiForWindowFn = UINT(WINAPI*)(HWND);
        static auto pGetDpiForWindow = reinterpret_cast<GetDpiForWindowFn>(
            reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForWindow")));
        if (pGetDpiForWindow) {
            return pGetDpiForWindow(hwnd);
        }
        return 96;
    }

    static bool IsShellOverview(HWND foreground, HWND taskbar) {
        if (!foreground) return false;
        wchar_t name[96]{};
        GetClassNameW(foreground, name, ARRAYSIZE(name));
        DWORD foregroundPid = 0, taskbarPid = 0;
        GetWindowThreadProcessId(foreground, &foregroundPid);
        if (taskbar) GetWindowThreadProcessId(taskbar, &taskbarPid);
        if (foregroundPid && foregroundPid == taskbarPid) {
            return wcscmp(name, L"XamlExplorerHostIslandWindow") == 0 ||
                   wcscmp(name, L"ForegroundStaging") == 0 ||
                   wcscmp(name, L"MultitaskingViewFrame") == 0 ||
                   wcscmp(name, L"TaskSwitcherWnd") == 0;
        }

        // Cache the image classification until the foreground process changes.
        thread_local DWORD cachedPid = 0;
        thread_local bool cachedSystemUi = false;
        if (foregroundPid != cachedPid) {
            cachedPid = foregroundPid;
            cachedSystemUi = false;
            HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, foregroundPid);
            if (process) {
                wchar_t image[MAX_PATH]{};
                DWORD length = ARRAYSIZE(image);
                if (QueryFullProcessImageNameW(process, 0, image, &length)) {
                    const auto* filename = wcsrchr(image, L'\\');
                    filename = filename ? filename + 1 : image;
                    cachedSystemUi = _wcsicmp(filename, L"StartMenuExperienceHost.exe") == 0 ||
                                     _wcsicmp(filename, L"SearchHost.exe") == 0 ||
                                     _wcsicmp(filename, L"ShellHost.exe") == 0 ||
                                     _wcsicmp(filename, L"ShellExperienceHost.exe") == 0;
                }
                CloseHandle(process);
            }
        }
        return cachedSystemUi;
    }

    static bool IsMonitorFullscreenOccupied(HWND hwndTaskbar) {
        HWND fg = GetForegroundWindow();
        if (!fg || !IsWindowVisible(fg)) return false;

        wchar_t cls[64]{};
        GetClassNameW(fg, cls, 64);
        if (wcscmp(cls, L"Shell_TrayWnd") == 0 ||
            wcscmp(cls, L"Shell_SecondaryTrayWnd") == 0 ||
            wcscmp(cls, L"Progman") == 0 ||
            wcscmp(cls, L"WorkerW") == 0) {
            return false;
        }

        if (IsShellOverview(fg, hwndTaskbar)) return false;

        HMONITOR tbMon = MonitorFromWindow(hwndTaskbar, MONITOR_DEFAULTTONEAREST);
        HMONITOR fgMon = MonitorFromWindow(fg, MONITOR_DEFAULTTONEAREST);
        if (tbMon != fgMon) return false;

        MONITORINFO mi{};
        mi.cbSize = sizeof(MONITORINFO);
        if (!GetMonitorInfoW(tbMon, &mi)) return false;

        RECT fgRc{};
        if (!GetWindowRect(fg, &fgRc)) return false;

        return fgRc.left <= mi.rcMonitor.left &&
               fgRc.top <= mi.rcMonitor.top &&
               fgRc.right >= mi.rcMonitor.right &&
               fgRc.bottom >= mi.rcMonitor.bottom;
    }

    // ========================================================================
    // 独立后台 UIA 采集线程
    // ========================================================================
    void WorkerThreadMain() {
        HRESULT hrCom = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        if (FAILED(hrCom)) return;

        ComPtr<IUIAutomation> uia;
        ComPtr<IUIAutomationCondition> uiaCond;
        ComPtr<IUIAutomationCacheRequest> uiaCache;

        if (SUCCEEDED(CoCreateInstance(
                CLSID_CUIAutomation, nullptr, CLSCTX_INPROC_SERVER,
                IID_IUIAutomation,
                reinterpret_cast<void**>(uia.ReleaseAndGetAddressOf()))) && uia) {
            InitWorkerUiaObjects(uia.Get(), uiaCond, uiaCache);
        }

        ULONGLONG trackUntilMs = 0;

        while (!m_workerStop.load(std::memory_order_acquire)) {
            const ULONGLONG now = GetTickCount64();
            DWORD waitMs = INFINITE;
            if (now < trackUntilMs) {
                waitMs = g_config.activeTrackPollMs;
            }

            DWORD waitRes = WaitForSingleObject(m_workerWakeEvent, waitMs);
            if (m_workerStop.load(std::memory_order_acquire)) break;

            if (waitRes == WAIT_OBJECT_0) {
                if (!m_pendingForceSnap.load(std::memory_order_acquire)) Sleep(g_config.workerCoalesceMs);
                if (m_workerStop.load(std::memory_order_acquire)) break;

                if (m_pendingExtendTrack.exchange(false, std::memory_order_acq_rel)) {
                    trackUntilMs = GetTickCount64() + g_config.activeTrackWindowMs;
                }
            }

            if (!m_enabled || !uia || !uiaCond || !uiaCache) continue;

            const bool forceSnap = m_pendingForceSnap.exchange(false, std::memory_order_acq_rel);
            std::vector<TaskbarSnapshot> snaps = CaptureAllTaskbarSnapshots(uia.Get(), uiaCond.Get(), uiaCache.Get());

            {
                std::lock_guard<std::mutex> lock(m_snapshotMutex);
                m_latestSnapshots = std::move(snaps);
                m_latestForceSnap = m_latestForceSnap || forceSnap;
                m_hasNewSnapshot = true;
            }

            if (m_msgHwnd && IsWindow(m_msgHwnd)) {
                PostMessageW(m_msgHwnd, AppIds::WM_UIA_UPDATED, 0, 0);
            }
        }

        uiaCache.Reset();
        uiaCond.Reset();
        uia.Reset();
        CoUninitialize();
    }

    static bool InitWorkerUiaObjects(
        IUIAutomation* uia,
        ComPtr<IUIAutomationCondition>& outCond,
        ComPtr<IUIAutomationCacheRequest>& outCache) {
        auto makeTypeCond = [&](CONTROLTYPEID typeId) -> ComPtr<IUIAutomationCondition> {
            VARIANT var;
            VariantInit(&var);
            var.vt = VT_I4;
            var.lVal = typeId;
            ComPtr<IUIAutomationCondition> cond;
            uia->CreatePropertyCondition(UIA_ControlTypePropertyId, var, cond.GetAddressOf());
            VariantClear(&var);
            return cond;
        };

        // 仅匹配 Button / SplitButton / Edit（移除 MenuItem 避免弹出菜单干扰）
        ComPtr<IUIAutomationCondition> cBtn   = makeTypeCond(UIA_ButtonControlTypeId);
        ComPtr<IUIAutomationCondition> cSplit = makeTypeCond(UIA_SplitButtonControlTypeId);
        ComPtr<IUIAutomationCondition> cEdit  = makeTypeCond(UIA_EditControlTypeId);
        if (!cBtn || !cSplit || !cEdit) return false;

        ComPtr<IUIAutomationCondition> or1;
        if (FAILED(uia->CreateOrCondition(cBtn.Get(), cSplit.Get(), or1.GetAddressOf()))) return false;
        if (FAILED(uia->CreateOrCondition(or1.Get(), cEdit.Get(), outCond.ReleaseAndGetAddressOf()))) return false;

        if (FAILED(uia->CreateCacheRequest(outCache.ReleaseAndGetAddressOf())) || !outCache) {
            return false;
        }
        outCache->AddProperty(UIA_BoundingRectanglePropertyId);
        outCache->AddProperty(UIA_IsOffscreenPropertyId);
        outCache->AddProperty(UIA_ClassNamePropertyId);
        outCache->AddProperty(UIA_NamePropertyId);
        return true;
    }

    static BOOL CALLBACK ContinueUnlessTaskbarXamlPopup(HWND popup, LPARAM owner) {
        if (GetWindow(popup, GW_OWNER) != reinterpret_cast<HWND>(owner) ||
            !IsWindowVisible(popup)) {
            return TRUE;
        }
        wchar_t popupClass[64]{};
        GetClassNameW(popup, popupClass, ARRAYSIZE(popupClass));
        return wcscmp(popupClass, L"Xaml_WindowedPopupClass") != 0;
    }

    static bool HasVisibleTaskbarXamlPopup(HWND hwndTaskbar) {
        return !EnumWindows(ContinueUnlessTaskbarXamlPopup, reinterpret_cast<LPARAM>(hwndTaskbar));
    }

    static bool IsWindowAbove(HWND candidate, HWND target) {
        if (!candidate || !target) return false;
        for (HWND cur = GetWindow(candidate, GW_HWNDNEXT); cur != nullptr; cur = GetWindow(cur, GW_HWNDNEXT)) {
            if (cur == target) return true;
        }
        return false;
    }

    static bool IsTaskbarContextPopupActive(HWND taskbar) {
        const HWND foreground = GetForegroundWindow();
        if (foreground) {
            DWORD foregroundPid = 0, taskbarPid = 0;
            GetWindowThreadProcessId(foreground, &foregroundPid);
            GetWindowThreadProcessId(taskbar, &taskbarPid);
            if (foregroundPid && foregroundPid == taskbarPid) {
                wchar_t name[64]{};
                GetClassNameW(foreground, name, ARRAYSIZE(name));
                if (wcscmp(name, L"Xaml_WindowedPopupClass") == 0 ||
                    wcscmp(name, L"#32768") == 0) {
                    return true;
                }
            }
        }
        return HasVisibleTaskbarXamlPopup(taskbar);
    }

    static bool IsTaskbarShellSurface(HWND taskbar) {
        const HWND foreground = GetForegroundWindow();
        if (IsShellOverview(foreground, taskbar)) return true;
        return IsTaskbarContextPopupActive(taskbar);
    }

    static std::vector<TaskbarSnapshot> CaptureAllTaskbarSnapshots(
        IUIAutomation* uia,
        IUIAutomationCondition* cond,
        IUIAutomationCacheRequest* cacheReq) {
        std::vector<TaskbarSnapshot> result;
        std::vector<HWND> taskbars = EnumerateTaskbars();

        for (HWND hwndTaskbar : taskbars) {
            if (!IsWindow(hwndTaskbar) || !IsWindowVisible(hwndTaskbar)) continue;

            RECT barRect{};
            if (!GetWindowRect(hwndTaskbar, &barRect)) continue;

            const int barW = barRect.right - barRect.left;
            const int barH = barRect.bottom - barRect.top;
            if (barW <= barH || barW <= 0 || barH <= 0) continue;

            UINT dpi = QueryWindowDpi(hwndTaskbar);
            float dpiScale = (dpi > 0) ? (static_cast<float>(dpi) / 96.0f) : 1.0f;

            TaskbarSnapshot snap;
            snap.hwnd = hwndTaskbar;
            snap.barRect = barRect;
            snap.dpiScale = dpiScale;

            if (IsTaskbarShellSurface(hwndTaskbar)) continue;
            CollectSplitSpansWorker(uia, cond, cacheReq, hwndTaskbar, barRect, dpiScale, snap);
            if (snap.appSpans.empty() && snap.traySpans.empty()) continue;
            // The shell can publish incomplete taskbar geometry during its transitions.
            if (IsTaskbarShellSurface(hwndTaskbar)) continue;

            result.push_back(std::move(snap));
        }

        return result;
    }

    struct RawItem {
        int left = 0;
        int right = 0;
        std::wstring id;
    };

    static void CollectSplitSpansWorker(
        IUIAutomation* uia,
        IUIAutomationCondition* cond,
        IUIAutomationCacheRequest* cacheReq,
        HWND hwndTaskbar,
        const RECT& barRect,
        float dpiScale,
        TaskbarSnapshot& outSnap) {
        const int barW = barRect.right - barRect.left;
        const int barH = barRect.bottom - barRect.top;

        // 严格过滤：单个控件最小 10 DIP、最大 165 DIP（排除大容器与误读面板）
        const int minItemW = static_cast<int>(std::lround(10.0f * dpiScale));
        const int minItemH = static_cast<int>(std::lround(10.0f * dpiScale));
        const int maxItemW = static_cast<int>(std::lround(165.0f * dpiScale));
        const int maxItemH = barH + static_cast<int>(std::lround(4.0f * dpiScale));

        std::vector<RawItem> rawItems;
        bool hasRightTrayItems = false;

        auto tryAddItemRect = [&](const RECT& rc, bool enforceMaxW, const wchar_t* id) {
            const int w = rc.right - rc.left;
            const int h = rc.bottom - rc.top;
            if (w < minItemW || h < minItemH || h > maxItemH) return;
            if (enforceMaxW && w > maxItemW) return;
            if (w > static_cast<int>(barW * 0.55f)) return;

            // 垂直中心点必须落在任务栏矩形内部，过滤弹出悬浮窗
            const int midY = (rc.top + rc.bottom) / 2;
            if (midY < barRect.top || midY > barRect.bottom) return;

            if (rc.right <= barRect.left || rc.left >= barRect.right) return;

            int localLeft  = std::clamp<int>(rc.left  - barRect.left, 0, barW);
            int localRight = std::clamp<int>(rc.right - barRect.left, 0, barW);
            if (localRight - localLeft >= minItemW) {
                rawItems.push_back({ localLeft, localRight, id });
                if (localLeft > barW / 2) {
                    hasRightTrayItems = true;
                }
            }
        };

        ComPtr<IUIAutomationElement> rootElem;
        if (SUCCEEDED(uia->ElementFromHandle(hwndTaskbar, rootElem.GetAddressOf())) && rootElem) {
            ComPtr<IUIAutomationElementArray> elemArray;
            if (SUCCEEDED(rootElem->FindAllBuildCache(
                    TreeScope_Descendants, cond, cacheReq, elemArray.GetAddressOf())) && elemArray) {
                int count = 0;
                elemArray->get_Length(&count);
                for (int i = 0; i < count; ++i) {
                    ComPtr<IUIAutomationElement> elem;
                    if (FAILED(elemArray->GetElement(i, elem.GetAddressOf())) || !elem) continue;

                    BOOL isOffscreen = FALSE;
                    if (SUCCEEDED(elem->get_CachedIsOffscreen(&isOffscreen)) && isOffscreen) {
                        continue;
                    }

                    RECT rc{};
                    if (SUCCEEDED(elem->get_CachedBoundingRectangle(&rc))) {
                        BSTR bCls = nullptr;
                        BSTR bName = nullptr;
                        elem->get_CachedClassName(&bCls);
                        elem->get_CachedName(&bName);

                        wchar_t idBuf[224]{};
                        swprintf(idBuf, 224, L"%ls|%ls",
                                 bCls ? bCls : L"", bName ? bName : L"");

                        if (bCls) SysFreeString(bCls);
                        if (bName) SysFreeString(bName);

                        tryAddItemRect(rc, true, idBuf);
                    }
                }
            }
        }

        if (!hasRightTrayItems) {
            if (HWND trayNotify = FindWindowExW(hwndTaskbar, nullptr, L"TrayNotifyWnd", nullptr)) {
                if (IsWindowVisible(trayNotify)) {
                    RECT trayRc{};
                    if (GetWindowRect(trayNotify, &trayRc)) {
                        tryAddItemRect(trayRc, false, L"TrayNotifyWnd");
                    }
                }
            }
        }

        if (rawItems.empty()) return;

        std::sort(rawItems.begin(), rawItems.end(),
                  [](const RawItem& a, const RawItem& b) {
                      return a.left < b.left;
                  });

        const int padLeft  = static_cast<int>(std::lround(g_config.islandPaddingLeft  * dpiScale));
        const int padRight = static_cast<int>(std::lround(g_config.islandPaddingRight * dpiScale));
        const int mergeGap = static_cast<int>(std::lround(g_config.clusterMergeGap    * dpiScale));
        const int edgeSnap = static_cast<int>(std::lround(g_config.screenEdgeSnapPx   * dpiScale));
        const int minGap   = static_cast<int>(std::lround(12.0f * dpiScale));

        struct Cluster {
            int left = 0;
            int right = 0;
            std::wstring rightId;
        };
        std::vector<Cluster> merged;
        for (const auto& item : rawItems) {
            if (merged.empty() || item.left - merged.back().right > mergeGap) {
                merged.push_back({ item.left, item.right, item.id });
            } else {
                if (item.right >= merged.back().right) {
                    merged.back().right = item.right;
                    merged.back().rightId = item.id;
                }
            }
        }

        for (auto& c : merged) {
            c.left  = std::max(0, c.left - padLeft);
            c.right = std::min(barW, c.right + padRight);

            if (c.left <= edgeSnap) c.left = 0;
            if (barW - c.right <= edgeSnap) c.right = barW;
        }

        std::vector<Cluster> finalClusters;
        for (const auto& c : merged) {
            if (finalClusters.empty() || c.left - finalClusters.back().right >= minGap) {
                finalClusters.push_back(c);
            } else {
                if (c.right >= finalClusters.back().right) {
                    finalClusters.back().right = c.right;
                    finalClusters.back().rightId = c.rightId;
                }
            }
        }

        // 拆分：右侧贴边且左边界在右半屏的归为【状态栏】，其余归为【应用图标区】
        for (auto& c : finalClusters) {
            if (c.right >= barW - 4 && c.left > barW / 2) {
                outSnap.traySpans.push_back({ c.left, barW });
            } else {
                outSnap.appSpans.push_back({ c.left, c.right });
                outSnap.appRightmostId = c.rightId;
            }
        }
    }

    bool EnsureBackdropDib(TaskbarCache& cache, HDC hdcScreen, int barW, int barH) {
        if (!cache.backdropHwnd || !IsWindow(cache.backdropHwnd)) {
            cache.backdropHwnd = CreateWindowExW(
                WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TOPMOST,
                kBackdropWndClass, L"", WS_POPUP,
                0, 0, 0, 0,
                nullptr, nullptr, m_hInstance, nullptr);
            if (!cache.backdropHwnd) return false;
        }

        return cache.backdrop.Ensure(hdcScreen, barW, barH);
    }

    static void HideBackdropWindow(TaskbarCache& cache) {
        cache.opticalProgress = 0.0f;
        if (cache.backdropHwnd && IsWindow(cache.backdropHwnd) && IsWindowVisible(cache.backdropHwnd)) {
            ShowWindow(cache.backdropHwnd, SW_HIDE);
        }
    }

    static void DestroyBackdropResources(HWND taskbar, TaskbarCache& cache) {
        {
            std::lock_guard<std::mutex> lock(g_backdropRangeMutex);
            g_backdropRanges.erase(taskbar);
        }
        if (cache.backdropHwnd && IsWindow(cache.backdropHwnd)) {
            DestroyWindow(cache.backdropHwnd);
        }
        cache.backdropHwnd = nullptr;

    }

    HRGN BuildDockRegionFromAnimated(
        int barW, int barH,
        const std::vector<AnimatedSpan>& spans,
        float dpiScale) const {
        Gdiplus::GraphicsPath path(Gdiplus::FillModeWinding);

        const float W        = static_cast<float>(barW);
        const float H        = static_cast<float>(barH);
        const float rgnInset = 2.4f * dpiScale;
        const float yTop     = std::clamp(g_config.dockMarginTop * dpiScale, 0.0f, H * 0.20f) + rgnInset;
        const float yBot     = H - std::clamp(g_config.dockMarginBottom * dpiScale, 0.0f, H * 0.20f) - rgnInset;

        for (const auto& s : spans) {
            float L = std::clamp(std::round(s.left),  0.0f, W);
            float R = std::clamp(std::round(s.right), 0.0f, W);
            if (L > 0.5f)     L += rgnInset;
            if (R < W - 0.5f) R -= rgnInset;
            if (R - L < 4.0f) continue;
            AppendDockIslandToPath(path, L, R, W, dpiScale, yTop, yBot, rgnInset - 0.5f * dpiScale);
        }

        Gdiplus::Region gdiRegion(&path);
        HRGN hrgn = nullptr;
        if (HDC hdcScreen = GetDC(nullptr)) {
            {
                Gdiplus::Graphics graphics(hdcScreen);
                hrgn = gdiRegion.GetHRGN(&graphics);
            }
            ReleaseDC(nullptr, hdcScreen);
        }
        return hrgn;
    }

    // 渲染 Dock 悬浮圆角胶囊（应用区四角圆角 + 状态栏左侧双圆角右侧贴边）
    static float GlassSmoothStep(float from, float to, float value) {
        const float t = std::clamp((value - from) / (to - from), 0.0f, 1.0f);
        return t * t * (3.0f - 2.0f * t);
    }

    // Port of the refraction and lighting equations in LiquidGlassWinUI's
    // LiquidGlass.hlsl (MIT). Distances here are physical pixels.
    static float GlassRefraction(float depth, float bezel, float ior) {
        if (ior <= 1.001f) return 0.0f;
        const float proximity = std::clamp(1.0f - depth / bezel, 0.0f, 0.985f);
        // tan(incidence - transmission), using Snell's law directly.
        const float sinI = proximity * proximity, sinT = sinI / ior;
        const float cosI = std::sqrt(1.0f - sinI * sinI), cosT = std::sqrt(1.0f - sinT * sinT);
        return (sinI * cosT - cosI * sinT) / (cosI * cosT + sinI * sinT);
    }

    static void UpdateDewBackdropRange(HWND taskbar, const std::vector<AnimatedSpan>& spans,
                                       const uint32_t* row, int offsetX, int sampleW) {
        BackdropRange range{1.0f, 0.0f};
        for (const auto& span : spans) {
            const int begin = std::clamp(offsetX + static_cast<int>(span.left), 0, sampleW);
            const int end = std::clamp(offsetX + static_cast<int>(std::ceil(span.right)), 0, sampleW);
            // Average small neighborhoods so a single bright pixel cannot change the whole tint.
            for (int x = begin; x < end;) {
                const int limit = std::min(end, x + 48);
                float sum = 0.0f;
                int count = 0;
                for (int sx = x; sx < limit; sx += 6) {
                    const uint32_t p = row[sx];
                    sum += 0.2126f * ((p >> 16) & 255) + 0.7152f * ((p >> 8) & 255) + 0.0722f * (p & 255);
                    ++count;
                }
                const float luma = sum / (255.0f * count);
                range.darkest = std::min(range.darkest, luma);
                range.brightest = std::max(range.brightest, luma);
                x = limit;
            }
        }
        if (range.darkest > range.brightest) return;
        {
            std::lock_guard<std::mutex> lock(g_backdropRangeMutex);
            auto& previous = g_backdropRanges[taskbar];
            if (std::abs(range.brightest - previous.brightest) < 0.05f &&
                std::abs(range.darkest - previous.darkest) < 0.05f) return;
            previous = range;
        }
        ApplyMaterialMode();
    }

    void DrawMaterialSurface(HWND taskbar, TaskbarCache& cache, HDC screen,
                             const std::vector<AnimatedSpan>& spans, int width, int height) {
        MONITORINFO monitor{sizeof(MONITORINFO), {}, {}, 0};
        if (!GetMonitorInfoW(MonitorFromWindow(taskbar, MONITOR_DEFAULTTONEAREST), &monitor)) return;
        const int padding = static_cast<int>(std::ceil(8.0f * cache.dpiScale));
        const int x0 = std::max(monitor.rcMonitor.left, cache.barRect.left - padding);
        const int y0 = std::max(monitor.rcMonitor.top, cache.barRect.top - padding);
        const int sampleW = std::min(monitor.rcMonitor.right, cache.barRect.right + padding) - x0;
        const int sampleH = std::min(monitor.rcMonitor.bottom, cache.barRect.bottom + padding) - y0;
        if (sampleW <= 0 || sampleH <= 0 || !cache.backdrop.pixels) return;

        const bool dew = g_materialMode == kDewGlassMaterial;
        const bool liquid = dew || g_materialMode == kLiquidGlassMaterial;
        // Shell menus can overlap the sample area while their transitions run.
        const bool captured = liquid && !cache.shellSurfaceActive &&
            cache.sampling.Ensure(screen, sampleW, sampleH) &&
            BitBlt(cache.sampling.dc, 0, 0, sampleW, sampleH, screen, x0, y0, SRCCOPY);
        if (captured) GdiFlush();
        {
            const auto* pixels = cache.sampling.pixels;
            const float dpi = cache.dpiScale;
            const float inset = 0.5f * dpi;
            const float h = static_cast<float>(height);
            const float top = std::clamp(g_config.dockMarginTop * dpi, 0.0f, h * 0.20f) + inset;
            const float bottom = h - std::clamp(g_config.dockMarginBottom * dpi, 0.0f, h * 0.20f) - inset;
            const bool transparentMode = (g_materialMode == 2);
            const bool micaMode = (g_materialMode == kMicaMaterial);
            const float targetOptical = 1.0f;
            if (cache.opticalProgress < targetOptical) {
                cache.opticalProgress = std::min(targetOptical, cache.opticalProgress + 0.18f);
            } else if (cache.opticalProgress > targetOptical) {
                cache.opticalProgress = std::max(targetOptical, cache.opticalProgress - 0.18f);
            }
            const float ior = 1.0f + 0.45f * cache.opticalProgress;
            const float r0 = (ior - 1.0f) / (ior + 1.0f);
            const float f0 = r0 * r0;
            float ambientLuma = 0.5f;
            if (captured && pixels && sampleW > 0 && sampleH > 2) {
                double sum = 0.0;
                int count = 0;
                for (int sx = 0; sx < sampleW; sx += 8) {
                    const uint32_t p = pixels[static_cast<size_t>(sampleW) + sx];
                    const float b = static_cast<float>(p & 0xffu) / 255.0f;
                    const float g = static_cast<float>((p >> 8) & 0xffu) / 255.0f;
                    const float r = static_cast<float>((p >> 16) & 0xffu) / 255.0f;
                    sum += 0.2126 * r + 0.7152 * g + 0.0722 * b;
                    ++count;
                }
                if (count > 0) {
                    ambientLuma = std::clamp(static_cast<float>(sum / count), 0.0f, 1.0f);
                }
            }
            if (dew && captured) {
                // Sample outside the taskbar, including when it is docked at the top.
                const int margin = cache.barRect.top - y0;
                const int sampleY = margin > 0 ? margin - 1 : cache.barRect.bottom - y0;
                if (sampleY >= 0 && sampleY < sampleH) {
                    UpdateDewBackdropRange(taskbar, spans, pixels + static_cast<size_t>(sampleY) * sampleW,
                                           cache.barRect.left - x0, sampleW);
                }
            }
            const float brightBoost = 1.0f - 0.15f * ambientLuma;
            const float shadowBoost = 0.90f + 0.25f * ambientLuma;
            const float flow = static_cast<float>(std::sin(static_cast<double>(GetTickCount64()) * 0.0012));

            const float bezelDip = dew ? 5.5f : (liquid ? 7.0f : 3.5f);
            const float bezel = std::min(bezelDip * dpi, (bottom - top) * 0.45f);
            const float rimScale = std::min(dpi, bezel / 3.25f);
            float surfaceOpacity = 0.0f;
            if (transparentMode) {
                surfaceOpacity = cache.shellSurfaceActive ? 0.04f : 0.0f;
            } else if (micaMode) {
                surfaceOpacity = cache.shellSurfaceActive ? 0.04f : 0.0f;
            } else if (liquid) {
                surfaceOpacity = cache.shellSurfaceActive ? 0.05f : 0.0f;
            } else {
                surfaceOpacity = cache.shellSurfaceActive ? 0.12f : 0.05f;
            }
            constexpr float surfaceColor = 0.18f;
            const uint32_t surface = (static_cast<uint32_t>(surfaceOpacity * 255.0f + 0.5f) << 24) |
                (static_cast<uint32_t>(surfaceColor * surfaceOpacity * 255.0f + 0.5f) * 0x010101u);
            for (const auto& span : spans) {
                const float left = std::round(span.left) + inset;
                const float right = std::round(span.right) - inset;
                if (right - left < 4.0f || bottom - top < 4.0f) continue;
                const float radius = std::min({std::max(2.0f, g_config.dockCornerRadius * dpi),
                                               (right - left) * 0.45f, (bottom - top) * 0.48f});
                const float shapeLeft = span.left <= 0.5f ? -radius : left;
                const float shapeRight = span.right >= width - 0.5f ? width + radius : right;
                const float midX = (shapeLeft + shapeRight) * 0.5f;
                const float midY = (top + bottom) * 0.5f;
                const float halfCoreW = (shapeRight - shapeLeft) * 0.5f - radius;
                const float halfCoreH = (bottom - top) * 0.5f - radius;
                const int firstX = std::max(0, static_cast<int>(std::floor(left)));
                const int endX = std::min(width, static_cast<int>(std::ceil(right)));
                for (int y = std::max(0, static_cast<int>(std::floor(top))); y < std::min(height, static_cast<int>(std::ceil(bottom))); ++y) {
                    const float py = y + 0.5f;
                    const float qy = std::abs(py - midY) - halfCoreH;
                    const float signY = std::copysign(1.0f, py - midY);
                    auto* row = cache.backdrop.pixels + static_cast<size_t>(y) * width;
                    for (int x = firstX; x < endX; ++x) {
                        const float px = x + 0.5f;
                        const float qx = std::abs(px - midX) - halfCoreW;
                        // Straight sides have an axis normal. Only the corner arc needs a length.
                        const bool arc = qx > 0.0f && qy > 0.0f;
                        const float radial = arc ? std::sqrt(qx * qx + qy * qy) : std::max(qx, qy);
                        const float depth = radius - radial;
                        auto& destination = row[x];
                        if (depth <= -0.5f) continue;
                        if (depth >= bezel) {
                            destination = surface;
                            continue;
                        }
                        const float fade = 1.0f - std::max(depth, 0.0f) / bezel;
                        const float edgeFade = GlassSmoothStep(0.0f, 1.0f, fade);
                        const float bend = captured ? GlassRefraction(std::max(depth, 0.0f), bezel, ior) : 0.0f;
                        const float signX = std::copysign(1.0f, px - midX);
                        const float nx = arc ? signX * qx / radial : (qx > qy ? signX : 0.0f);
                        const float ny = arc ? signY * qy / radial : (qx > qy ? 0.0f : signY);
                        // Read just outside the cropped contour, never through the native icons or our overlay.
                        const float reach = depth + (2.0f + 2.8f * bend) * dpi;
                        const auto sample = [&](float offset, unsigned shift) {
                            const float sampleX = cache.barRect.left - x0 + px + nx * offset - 0.5f;
                            const float sampleY = cache.barRect.top - y0 + py + ny * offset - 0.5f;
                            if (sampleX < 0 || sampleY < 0 || sampleX >= sampleW - 1 || sampleY >= sampleH - 1) {
                                return 0.0f;
                            }
                            const int sx = static_cast<int>(sampleX), sy = static_cast<int>(sampleY);
                            const float fx = sampleX - sx, fy = sampleY - sy;
                            const auto index = static_cast<size_t>(sy) * sampleW + sx;
                            const auto value = [&](size_t at) { return static_cast<float>((pixels[at] >> shift) & 0xffu); };
                            const float nearRow = value(index) + (value(index + 1) - value(index)) * fx;
                            const float farRow = value(index + sampleW) +
                                (value(index + sampleW + 1) - value(index + sampleW)) * fx;
                            return (nearRow + (farRow - nearRow) * fy) / 255.0f;
                        };
                        const float localX = px + nx * reach;
                        const float localY = py + ny * reach;
                        const float safeBottom = static_cast<float>(y0 + sampleH - cache.barRect.top - 1);
                        const float captureFade = GlassSmoothStep(0.0f, 3.0f * dpi, localY + cache.barRect.top - y0) *
                            GlassSmoothStep(0.0f, 2.0f * dpi, safeBottom - localY) *
                            GlassSmoothStep(0.0f, 2.0f * dpi, localX + cache.barRect.left - x0) *
                            GlassSmoothStep(0.0f, 2.0f * dpi, x0 + sampleW - cache.barRect.left - localX - 1);
                        const float coverage = GlassSmoothStep(0.0f, 1.2f * dpi, depth);
                        const float refractionAlpha = captured ? edgeFade * coverage * captureFade * (0.34f * cache.opticalProgress) : 0.0f;
                        const float dispersion = std::min(0.45f, bend * 0.32f) * dpi * edgeFade;
                        const float f2 = edgeFade * edgeFade;
                        const float fresnel = f0 + (1.0f - f0) * (f2 * f2 * edgeFade);
                        // Physically-based glass edge: ambient-adapted contact shadow + smooth Fresnel specular rim.
                        const float edgeCoverage = GlassSmoothStep(-0.5f, 0.5f, depth);
                        const float topLight = std::clamp(-ny * 0.88f - nx * (0.18f + 0.08f * flow), 0.0f, 1.0f);
                        const float bottomShadow = std::clamp(ny * 0.85f + nx * 0.15f, 0.0f, 1.0f);
                        const float outerRim = edgeCoverage *
                            (1.0f - GlassSmoothStep(0.25f * rimScale, 0.95f * rimScale, depth)) *
                            (0.22f + 0.16f * bottomShadow) * shadowBoost;
                        const float innerRim = GlassSmoothStep(0.35f * rimScale, 0.90f * rimScale, depth) *
                            (1.0f - GlassSmoothStep(1.15f * rimScale, 2.40f * rimScale, depth));
                        const float outlineHighlight = innerRim * (0.28f + 0.32f * topLight) *
                            (0.55f + 0.45f * cache.opticalProgress) * brightBoost;
                        const float glassSheen = liquid
                            ? coverage * f2 * edgeFade * (0.04f + 0.22f * topLight + 0.16f * fresnel) * brightBoost * cache.opticalProgress
                            : 0.0f;
                        float highlight = outlineHighlight + glassSheen * (1.0f - outlineHighlight);
                        if (dew) {
                            // A broad upper-left softbox and a smaller lower-right return.
                            // Both reflections travel around the curved ends of each island.
                            const float u = std::clamp((px - left) / (right - left), 0.0f, 1.0f);
                            const float key = std::max(0.0f, -0.52f * nx - 0.85f * ny);
                            const float bounce = std::max(0.0f, 0.75f * nx + 0.66f * ny);
                            const float keyLight = key * key * (1.0f - GlassSmoothStep(0.08f, 0.82f, u));
                            const float returnLight = bounce * bounce * GlassSmoothStep(0.45f, 0.96f, u);
                            const float light = 0.12f + 0.68f * keyLight + 0.48f * returnLight;
                            const float lip = edgeCoverage * (1.0f - GlassSmoothStep(0.32f * dpi, 1.90f * dpi, depth));
                            highlight = (lip * light + innerRim * 0.16f * keyLight +
                                coverage * f2 * 0.18f * returnLight) * brightBoost;
                        }
                        const float shadowWeight = outerRim * (1.0f - highlight);
                        const float colorWeight = refractionAlpha * (1.0f - highlight - shadowWeight);
                        const float edgeAlpha = highlight + shadowWeight + colorWeight;
                        const float surfaceWeight = surfaceOpacity * edgeCoverage * (1.0f - edgeAlpha);
                        const float alpha = edgeAlpha + surfaceWeight;
                        uint32_t premultiplied = static_cast<uint32_t>(alpha * 255.0f + 0.5f) << 24;
                        for (const auto shift : {0u, 8u, 16u}) {
                            const float offset = reach + (shift == 0 ? -dispersion : (shift == 16 ? dispersion : 0.0f));
                            const float color = surfaceColor * surfaceWeight + highlight * 0.98f + shadowWeight * 0.055f +
                                (colorWeight > 0.0f ? sample(offset, shift) * colorWeight : 0.0f);
                            premultiplied |= static_cast<uint32_t>(color * 255.0f + 0.5f) << shift;
                        }
                        destination = premultiplied;
                    }
                }
            }
        }
    }

    void ApplyDockRegion(HWND hwndTaskbar, TaskbarCache& cache, bool layoutOnly = false) {
        cache.isFullscreen = !cache.shellSurfaceActive && IsMonitorFullscreenOccupied(hwndTaskbar);
        if (cache.isFullscreen) {
            HideBackdropWindow(cache);
            return;
        }

        const int barW = cache.barRect.right - cache.barRect.left;
        const int barH = cache.barRect.bottom - cache.barRect.top;
        if (barW <= 0 || barH <= 0) return;

        // 合并应用区与状态栏区的当前动画帧
        auto& allAnimated = cache.renderSpans;
        allAnimated.clear();
        allAnimated.reserve(cache.app.current.size() + cache.tray.current.size());
        allAnimated.insert(allAnimated.end(), cache.app.current.begin(), cache.app.current.end());
        allAnimated.insert(allAnimated.end(), cache.tray.current.begin(), cache.tray.current.end());
        if (allAnimated.empty()) return;

        auto& roundedSpans = cache.roundedSpans;
        roundedSpans.clear();
        roundedSpans.reserve(allAnimated.size());
        for (const auto& s : allAnimated) {
            roundedSpans.push_back({
                static_cast<int>(std::lround(s.left)),
                static_cast<int>(std::lround(s.right))
            });
        }
        // The window region keeps the space outside the Dock transparent in every material mode.
        const bool sameShape = roundedSpans == cache.lastAppliedRgnSpans;
        if (layoutOnly && sameShape && cache.opticalProgress >= 1.0f &&
            IsWindowVisible(cache.backdropHwnd)) return;
        if (IsWindowVisible(hwndTaskbar) && !sameShape) {
            HRGN region = BuildDockRegionFromAnimated(barW, barH, allAnimated, cache.dpiScale);
            if (region) {
                if (SetWindowRgn(hwndTaskbar, region, TRUE)) {
                    cache.lastAppliedRgnSpans.swap(roundedSpans);
                } else {
                    DeleteObject(region);
                }
            }
        }

        if (g_materialMode == 0) {
            HideBackdropWindow(cache);
            return;
        }

        HDC screen = GetDC(nullptr);
        if (!screen) return;
        if (!EnsureBackdropDib(cache, screen, barW, barH)) {
            ReleaseDC(nullptr, screen);
            return;
        }

        if (cache.backdrop.pixels) {
            GdiFlush();
            std::fill_n(cache.backdrop.pixels, static_cast<size_t>(barW) * barH, 0u);
        }
        DrawMaterialSurface(hwndTaskbar, cache, screen, allAnimated, barW, barH);

        POINT location{cache.barRect.left, cache.barRect.top};
        POINT origin{};
        SIZE size{barW, barH};
        BLENDFUNCTION blending{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
        if (UpdateLayeredWindow(cache.backdropHwnd, screen, &location, &size, cache.backdrop.dc,
                                &origin, 0, &blending, ULW_ALPHA)) {
            cache.lastPresentedMs = GetTickCount64();
            if (!IsWindowVisible(cache.backdropHwnd)) {
                SetWindowPos(cache.backdropHwnd, HWND_TOPMOST, 0, 0, 0, 0,
                             SWP_NOACTIVATE | SWP_SHOWWINDOW | SWP_NOOWNERZORDER |
                             SWP_NOMOVE | SWP_NOSIZE);
            }
        }
        ReleaseDC(nullptr, screen);
    }

    void InstallWinEventHooks() {
        constexpr DWORD flags = WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS;

        m_hooks.push_back(SetWinEventHook(
            EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND,
            nullptr, WinEventProc, 0, 0, flags));

        m_hooks.push_back(SetWinEventHook(
            EVENT_OBJECT_CREATE, EVENT_OBJECT_HIDE,
            nullptr, WinEventProc, 0, 0, flags));

        // 仅监听 explorer.exe 内部的 REORDER / LOCATIONCHANGE，避免全系统窗口移动导致无谓唤醒
        DWORD explorerPid = 0;
        if (HWND hwndTray = FindWindowW(L"Shell_TrayWnd", nullptr)) {
            GetWindowThreadProcessId(hwndTray, &explorerPid);
        }
        m_hooks.push_back(SetWinEventHook(
            EVENT_OBJECT_REORDER, EVENT_OBJECT_LOCATIONCHANGE,
            nullptr, WinEventProc, explorerPid, 0, flags));

        if (!m_mouseHook) {
            m_mouseHook = SetWindowsHookExW(WH_MOUSE_LL, LowLevelMouseProc, m_hInstance, 0);
        }
    }

    void UninstallWinEventHooks() {
        if (m_mouseHook) {
            UnhookWindowsHookEx(m_mouseHook);
            m_mouseHook = nullptr;
        }
        m_swallowNextLButtonUp = false;

        for (HWINEVENTHOOK h : m_hooks) {
            if (h) UnhookWinEvent(h);
        }
        m_hooks.clear();
    }

    // 仅当点击落在可见任务栏透明区，且未被开始菜单/右键菜单/置顶浮窗遮挡时，才触发任务视图
    bool IsPointInTransparentTaskbarArea(POINT pt) const {
        if (!IsEnabled() || !g_config.enableTaskViewClick) return false;
        for (const auto& [hwnd, cache] : m_caches) {
            if (!cache.initialized || cache.isFullscreen) continue;
            if (!IsWindow(hwnd) || !IsWindowVisible(hwnd)) continue;
            if (!PtInRect(&cache.barRect, pt)) continue;

            const float localX = static_cast<float>(pt.x - cache.barRect.left);
            for (const auto& s : cache.app.current) {
                if (localX >= s.left - 2.0f && localX <= s.right + 2.0f) return false;
            }
            for (const auto& s : cache.tray.current) {
                if (localX >= s.left - 2.0f && localX <= s.right + 2.0f) return false;
            }

            HWND hit = WindowFromPoint(pt);
            if (hit && hit != hwnd && !IsChild(hwnd, hit)) {
                HWND hitRoot = GetAncestor(hit, GA_ROOT);
                wchar_t cls[64]{};
                if (hitRoot) GetClassNameW(hitRoot, cls, 64);
                const bool isDesktopOrTaskbar =
                    (hitRoot == hwnd) ||
                    (wcscmp(cls, L"Progman") == 0) ||
                    (wcscmp(cls, L"WorkerW") == 0);
                if (!isDesktopOrTaskbar) return false;
            }
            return true;
        }
        return false;
    }

    static LRESULT CALLBACK LowLevelMouseProc(int nCode, WPARAM wParam, LPARAM lParam) {
        if (nCode == HC_ACTION && s_instance) {
            const auto* ms = reinterpret_cast<const MSLLHOOKSTRUCT*>(lParam);
            if (wParam == WM_LBUTTONDOWN) {
                if (s_instance->IsPointInTransparentTaskbarArea(ms->pt)) {
                    s_instance->m_swallowNextLButtonUp = true;
                    if (s_instance->m_msgHwnd && IsWindow(s_instance->m_msgHwnd)) {
                        PostMessageW(s_instance->m_msgHwnd, AppIds::WM_OPEN_TASKVIEW, 0, 0);
                    }
                    return 1;
                }
            } else if (wParam == WM_LBUTTONUP) {
                if (s_instance->m_swallowNextLButtonUp) {
                    s_instance->m_swallowNextLButtonUp = false;
                    return 1;
                }
            }
        }
        return CallNextHookEx(nullptr, nCode, wParam, lParam);
    }

    static void CALLBACK WinEventProc(
        HWINEVENTHOOK /*hWinEventHook*/,
        DWORD event,
        HWND hwnd,
        LONG idObject,
        LONG idChild,
        DWORD /*dwEventThread*/,
        DWORD /*dwmsEventTime*/) {
        if (!s_instance || !s_instance->m_enabled) return;

        bool relevant = false;
        if (event == EVENT_SYSTEM_FOREGROUND) {
            relevant = true;
        } else if (s_instance->IsTaskbarOrChild(hwnd)) {
            relevant = true;
        } else if (idObject == OBJID_WINDOW && idChild == CHILDID_SELF &&
                   (event == EVENT_OBJECT_CREATE || event == EVENT_OBJECT_DESTROY ||
                    event == EVENT_OBJECT_SHOW   || event == EVENT_OBJECT_HIDE)) {
            relevant = true;
        }

        if (relevant) {
            s_instance->RequestAsyncRefresh(false, true);
        }
    }

public:
    static void TriggerTaskView() {
        INPUT inputs[4]{};
        inputs[0].type = INPUT_KEYBOARD;
        inputs[0].ki.wVk = VK_LWIN;
        inputs[1].type = INPUT_KEYBOARD;
        inputs[1].ki.wVk = VK_TAB;
        inputs[2].type = INPUT_KEYBOARD;
        inputs[2].ki.wVk = VK_TAB;
        inputs[2].ki.dwFlags = KEYEVENTF_KEYUP;
        inputs[3].type = INPUT_KEYBOARD;
        inputs[3].ki.wVk = VK_LWIN;
        inputs[3].ki.dwFlags = KEYEVENTF_KEYUP;
        SendInput(4, inputs, sizeof(INPUT));
    }

    static inline TaskbarBeautifier* s_instance = nullptr;

private:
    HWND m_msgHwnd = nullptr;
    HWND m_lastForeground = nullptr;
    HINSTANCE m_hInstance = nullptr;
    ULONG_PTR m_gdiplusToken = 0;
    LARGE_INTEGER m_qpcFreq{};
    std::atomic<bool> m_enabled{ true };
    bool m_animTimerRunning = false;
    bool m_highResTimerActive = false;
    bool m_sysAnimEnabled = true;
    UINT m_frameIntervalMs = 16;


    std::thread m_workerThread;
    HANDLE m_workerWakeEvent = nullptr;
    std::atomic<bool> m_workerStop{ false };
    std::atomic<bool> m_pendingForceSnap{ false };
    std::atomic<bool> m_pendingExtendTrack{ false };

    std::mutex m_snapshotMutex;
    std::vector<TaskbarSnapshot> m_latestSnapshots;
    bool m_latestForceSnap = false;
    bool m_hasNewSnapshot = false;

    std::mutex m_knownMutex;
    std::vector<HWND> m_knownTaskbars;

    std::vector<HWINEVENTHOOK> m_hooks;
    HHOOK m_mouseHook = nullptr;
    bool  m_swallowNextLButtonUp = false;
    std::unordered_map<HWND, TaskbarCache> m_caches;
};

// ============================================================================
// 配置持久化（BeautyBar.ini）与开机自启管理
// ============================================================================
static std::wstring GetIniPath() {
    wchar_t path[MAX_PATH]{};
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    if (wchar_t* slash = wcsrchr(path, L'\\')) {
        wcscpy_s(slash + 1, MAX_PATH - static_cast<size_t>(slash + 1 - path), L"BeautyBar.ini");
    }
    const std::wstring portableIni = path;
    const std::wstring marker = portableIni.substr(0, portableIni.find_last_of(L'\\') + 1)
        + L"BeautyBar.shared.ini";
    if (GetFileAttributesW(marker.c_str()) == INVALID_FILE_ATTRIBUTES) return portableIni;

    wchar_t localAppData[MAX_PATH]{};
    if (FAILED(SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, SHGFP_TYPE_CURRENT, localAppData))) {
        return {};
    }
    const std::wstring settingsDir = std::wstring(localAppData) + L"\\BeautyBar";
    if (!CreateDirectoryW(settingsDir.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS) {
        return {};
    }
    return settingsDir + L"\\BeautyBar.ini";
}

// TranslucentTB 2026.4 ExplorerTAP client ABI. BeautyBar loads the official
// component directly and owns the settings and lifetime of the material.
enum class TaskbarBrush { Acrylic, SolidColor };

struct TaskbarAppearanceService : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE SetTaskbarAppearance(HWND, TaskbarBrush, UINT) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetTaskbarBlur(HWND, UINT, FLOAT) = 0;
    virtual HRESULT STDMETHODCALLTYPE ReturnTaskbarToDefaultAppearance(HWND) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetTaskbarBorderVisibility(HWND, BOOL) = 0;
    virtual HRESULT STDMETHODCALLTYPE RestoreAllTaskbarsToDefault() = 0;
    virtual HRESULT STDMETHODCALLTYPE RestoreAllTaskbarsToDefaultWhenProcessDies(DWORD) = 0;
};

static std::atomic<int> g_requestedMaterial{0};
static HANDLE g_materialWake = nullptr;
static HANDLE g_materialStop = nullptr;
static std::thread g_materialWorker;

static HRESULT SetNativeTaskbarMaterial(TaskbarAppearanceService& service, HWND taskbar, int mode) {
    DWORD lightTheme = 0;
    DWORD size = sizeof(lightTheme);
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                 L"SystemUsesLightTheme", RRF_RT_REG_DWORD, nullptr, &lightTheme, &size);
    const UINT tint = lightTheme ? 0x00F7F4F0 : 0x002B2724;
    const auto withOpacity = [tint](UINT opacity) { return tint | (opacity << 24); };
    HRESULT result = E_INVALIDARG;
    switch (mode) {
        case 0: result = service.ReturnTaskbarToDefaultAppearance(taskbar); break;
        case 1: result = service.SetTaskbarAppearance(taskbar, TaskbarBrush::Acrylic, withOpacity(0x78)); break;
        case 2: result = service.SetTaskbarAppearance(taskbar, TaskbarBrush::SolidColor, withOpacity(0x16)); break;
        case 3: result = service.SetTaskbarBlur(taskbar, withOpacity(0x52), 14.0f); break;
        case kLiquidGlassMaterial: {
            // Crystal-clear optical glass base (~2px D2D sigma) paired with Fresnel rim & IOR refraction.
            const UINT macTint = lightTheme ? 0x18FFFFFFu : 0x181C1E22u;
            result = service.SetTaskbarBlur(taskbar, macTint, 6.0f);
            break;
        }
        case kDewGlassMaterial: {
            // Keep theme-dependent contrast underneath native text and icons.
            BackdropRange range;
            {
                std::lock_guard<std::mutex> lock(g_backdropRangeMutex);
                const auto it = g_backdropRanges.find(taskbar);
                if (it != g_backdropRanges.end()) range = it->second;
            }
            const float adverseLuma = lightTheme ? 1.0f - range.darkest : range.brightest;
            const float t = std::clamp((adverseLuma - 0.30f) / 0.60f, 0.0f, 1.0f);
            const UINT opacity = static_cast<UINT>(48.0f + (lightTheme ? 94.0f : 118.0f) * t * t * (3.0f - 2.0f * t));
            const UINT tint = (opacity << 24) | (lightTheme ? 0x00FFF9F4u : 0x001F1914u);
            result = service.SetTaskbarBlur(taskbar, tint, 12.0f);
            break;
        }
        case kMicaMaterial: {
            const UINT macTint = lightTheme ? 0x28FFFFFFu : 0x241E1E1Eu;
            result = service.SetTaskbarBlur(taskbar, macTint, 36.0f);
            break;
        }
    }
    if (FAILED(result)) return result;
    return service.SetTaskbarBorderVisibility(taskbar, TRUE);
}

struct MaterialUpdate {
    TaskbarAppearanceService* service;
    int mode;
    HWND primary;
    HRESULT result = S_OK;
};

static BOOL CALLBACK UpdateTaskbarMaterial(HWND hwnd, LPARAM param) {
    auto& update = *reinterpret_cast<MaterialUpdate*>(param);
    wchar_t name[64]{};
    GetClassNameW(hwnd, name, ARRAYSIZE(name));
    if (hwnd == update.primary || wcscmp(name, L"Shell_SecondaryTrayWnd") != 0) return TRUE;
    const HRESULT result = SetNativeTaskbarMaterial(*update.service, hwnd, update.mode);
    if (FAILED(result)) update.result = result;
    return TRUE;
}

static void MaterialWorker() {
    const HRESULT apartment = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (FAILED(apartment)) return;
    HMODULE module = nullptr;
    wchar_t path[MAX_PATH]{};
    const DWORD length = GetModuleFileNameW(nullptr, path, ARRAYSIZE(path));
    if (length && length < ARRAYSIZE(path)) {
        std::wstring dll(path, length);
        const auto slash = dll.find_last_of(L"\\/");
        if (slash != std::wstring::npos) {
            dll.resize(slash + 1);
            dll += L"ExplorerTAP.dll";
            module = LoadLibraryExW(dll.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
        }
    }
    using Connect = HRESULT (*)(HWND, REFIID, void**);
    Connect connect = nullptr;
    if (module) {
        const FARPROC symbol = GetProcAddress(module, "InjectExplorerTAP");
        static_assert(sizeof(symbol) == sizeof(connect));
        std::memcpy(&connect, &symbol, sizeof(connect));
    }
    if (connect) {
        const IID iid = {0x5bcf9150, 0xc28a, 0x4ef2, {0x91, 0x3c, 0x4c, 0x3e, 0xa2, 0xf5, 0xea, 0xd0}};
        ComPtr<TaskbarAppearanceService> service;
        DWORD attachedPid = 0;
        int appliedMode = -1;
        const HANDLE signals[] = {g_materialStop, g_materialWake};
        while (WaitForSingleObject(g_materialStop, 0) != WAIT_OBJECT_0) {
            const HWND taskbar = FindWindowW(L"Shell_TrayWnd", nullptr);
            DWORD pid = 0;
            if (taskbar) GetWindowThreadProcessId(taskbar, &pid);
            if (pid != attachedPid) {
                service.Reset();
                attachedPid = pid;
                appliedMode = -1;
            }
            const int mode = g_requestedMaterial.load(std::memory_order_acquire);
            if (!service && taskbar) {
                const HRESULT hr = connect(taskbar, iid, reinterpret_cast<void**>(service.GetAddressOf()));
                if (FAILED(hr)) service.Reset();
                if (service) service->RestoreAllTaskbarsToDefaultWhenProcessDies(GetCurrentProcessId());
            }
            if (service && (mode != appliedMode || WaitForSingleObject(g_materialWake, 0) == WAIT_OBJECT_0)) {
                // In shell overview, the primary taskbar may be absent from EnumWindows.
                // Apply to the known HWND first; enumeration is only for secondary displays.
                MaterialUpdate update{service.Get(), mode, taskbar};
                if (taskbar) update.result = SetNativeTaskbarMaterial(*service.Get(), taskbar, mode);
                EnumWindows(UpdateTaskbarMaterial, reinterpret_cast<LPARAM>(&update));
                if (SUCCEEDED(update.result)) appliedMode = mode;
            }
            const DWORD signal = WaitForMultipleObjects(ARRAYSIZE(signals), signals, FALSE, 1500);
            if (signal == WAIT_OBJECT_0) break;
            if (signal == WAIT_OBJECT_0 + 1) appliedMode = -1;
        }
        if (service) service->RestoreAllTaskbarsToDefault();
    }
    CoUninitialize();
    // The proxy/stub registered by ExplorerTAP can be used until apartment shutdown.
    if (module) FreeLibrary(module);
}

static bool ApplyMaterialMode() {
    if (!g_materialWake) return false;
    g_requestedMaterial.store(g_materialMode, std::memory_order_release);
    return SetEvent(g_materialWake) != FALSE;
}

static void StartMaterialBackend() {
    g_materialWake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    g_materialStop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!g_materialWake || !g_materialStop) return;
    ApplyMaterialMode();
    g_materialWorker = std::thread(MaterialWorker);
}

static void StopMaterialBackend() {
    if (g_materialStop) SetEvent(g_materialStop);
    if (g_materialWorker.joinable()) g_materialWorker.join();
    if (g_materialWake) CloseHandle(g_materialWake);
    if (g_materialStop) CloseHandle(g_materialStop);
}

static void LoadConfigFromIni() {
    const std::wstring ini = GetIniPath();
    if (ini.empty() || GetFileAttributesW(ini.c_str()) == INVALID_FILE_ATTRIBUTES) return;

    g_materialMode = std::clamp<int>(GetPrivateProfileIntW(L"BeautyBar", L"TaskbarMaterial", 0, ini.c_str()), 0, kDewGlassMaterial);
    const int padLR = std::clamp<int>(GetPrivateProfileIntW(L"BeautyBar", L"PaddingLR", 8, ini.c_str()), 2, 24);
    g_config.islandPaddingLeft   = static_cast<float>(padLR);
    g_config.islandPaddingRight  = static_cast<float>(padLR);
    g_config.dockCornerRadius    = static_cast<float>(std::clamp<int>(GetPrivateProfileIntW(L"BeautyBar", L"CornerRadius", 8, ini.c_str()), 2, 20));
    const int marginTB = std::clamp<int>(GetPrivateProfileIntW(L"BeautyBar", L"MarginTB", 2, ini.c_str()), 0, 8);
    g_config.dockMarginTop       = static_cast<float>(marginTB);
    g_config.dockMarginBottom    = static_cast<float>(marginTB);
    g_config.animSpeedPct        = std::clamp<int>(GetPrivateProfileIntW(L"BeautyBar", L"AnimSpeedPct", 100, ini.c_str()), 50, 150);
    g_config.enableTaskViewClick = (GetPrivateProfileIntW(L"BeautyBar", L"TaskViewClick", 1, ini.c_str()) != 0);
}

static void SaveConfigToIni() {
    const std::wstring ini = GetIniPath();
    if (ini.empty()) return;
    auto writeInt = [&](const wchar_t* key, int val) {
        wchar_t buf[32]{};
        swprintf(buf, 32, L"%d", val);
        WritePrivateProfileStringW(L"BeautyBar", key, buf, ini.c_str());
    };
    writeInt(L"TaskbarMaterial", g_materialMode);
    writeInt(L"PaddingLR", static_cast<int>(std::lround(g_config.islandPaddingLeft)));
    writeInt(L"CornerRadius", static_cast<int>(std::lround(g_config.dockCornerRadius)));
    writeInt(L"MarginTB", static_cast<int>(std::lround(g_config.dockMarginTop)));
    writeInt(L"AnimSpeedPct", g_config.animSpeedPct);
    writeInt(L"TaskViewClick", g_config.enableTaskViewClick ? 1 : 0);
}

static bool IsAutoStartEnabled() {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER,
                      L"Software\\Microsoft\\Windows\\CurrentVersion\\Run",
                      0, KEY_READ, &hKey) != ERROR_SUCCESS) {
        return false;
    }
    DWORD type = 0, size = 0;
    const bool exists = (RegQueryValueExW(hKey, L"BeautyBar", nullptr, &type, nullptr, &size) == ERROR_SUCCESS);
    RegCloseKey(hKey);
    return exists;
}

static void SetAutoStartEnabled(bool enable) {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER,
                      L"Software\\Microsoft\\Windows\\CurrentVersion\\Run",
                      0, KEY_SET_VALUE, &hKey) != ERROR_SUCCESS) {
        return;
    }
    if (enable) {
        wchar_t exePath[MAX_PATH]{};
        GetModuleFileNameW(nullptr, exePath, MAX_PATH);
        std::wstring val = L"\"";
        val += exePath;
        val += L"\"";
        RegSetValueExW(hKey, L"BeautyBar", 0, REG_SZ,
                       reinterpret_cast<const BYTE*>(val.c_str()),
                       static_cast<DWORD>((val.size() + 1) * sizeof(wchar_t)));
    } else {
        RegDeleteValueW(hKey, L"BeautyBar");
    }
    RegCloseKey(hKey);
}

static std::wstring CurrentUserSid() {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return {};
    DWORD size = 0;
    GetTokenInformation(token, TokenUser, nullptr, 0, &size);
    std::vector<BYTE> info(size);
    const BOOL read = GetTokenInformation(token, TokenUser, info.data(), size, &size);
    CloseHandle(token);
    LPWSTR sid = nullptr;
    if (!read || !ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(info.data())->User.Sid, &sid)) return {};
    std::wstring result(sid);
    LocalFree(sid);
    return result;
}

// mode: -1 queries the task, 0 deletes it, and 1 registers it.
static HRESULT PriorityStartupTask(int mode) {
    const std::wstring sid = CurrentUserSid();
    if (sid.empty()) return E_FAIL;
    CLSID serviceClass{};
    HRESULT hr = CLSIDFromProgID(L"Schedule.Service", &serviceClass);
    if (FAILED(hr)) return hr;
    ComPtr<ITaskService> service;
    const IID serviceIid = {0x2faba4c7, 0x4da9, 0x4013, {0x96, 0x97, 0x20, 0xcc, 0x3f, 0xd4, 0x0f, 0x85}};
    hr = CoCreateInstance(serviceClass, nullptr, CLSCTX_INPROC_SERVER, serviceIid,
                          reinterpret_cast<void**>(service.GetAddressOf()));
    if (FAILED(hr)) return hr;
    VARIANT empty{};
    hr = service->Connect(empty, empty, empty, empty);
    if (FAILED(hr)) return hr;

    ComPtr<ITaskFolder> folder;
    BSTR root = SysAllocString(L"\\");
    hr = service->GetFolder(root, folder.GetAddressOf());
    SysFreeString(root);
    if (FAILED(hr)) return hr;
    BSTR name = SysAllocString((L"BeautyBar-" + sid).c_str());
    ComPtr<IRegisteredTask> task;
    if (mode < 0) {
        hr = folder->GetTask(name, task.GetAddressOf());
    } else if (mode == 0) {
        hr = folder->DeleteTask(name, 0);
        if (hr == HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND)) hr = S_OK;
    } else {
        wchar_t path[32768]{};
        const DWORD length = GetModuleFileNameW(nullptr, path, ARRAYSIZE(path));
        if (length == 0 || length >= ARRAYSIZE(path)) {
            SysFreeString(name);
            return E_FAIL;
        }
        std::wstring command;
        for (const wchar_t c : std::wstring(path, length)) {
            if (c == L'&') command += L"&amp;";
            else if (c == L'<') command += L"&lt;";
            else if (c == L'>') command += L"&gt;";
            else command += c;
        }
        const std::wstring xml =
            L"<Task version='1.2' xmlns='http://schemas.microsoft.com/windows/2004/02/mit/task'>"
            L"<Triggers><LogonTrigger><UserId>" + sid + L"</UserId></LogonTrigger></Triggers>"
            L"<Principals><Principal id='User'><UserId>" + sid +
            L"</UserId><LogonType>InteractiveToken</LogonType><RunLevel>LeastPrivilege</RunLevel></Principal></Principals>"
            L"<Settings><DisallowStartIfOnBatteries>false</DisallowStartIfOnBatteries>"
            L"<StopIfGoingOnBatteries>false</StopIfGoingOnBatteries>"
            L"<ExecutionTimeLimit>PT0S</ExecutionTimeLimit></Settings>"
            L"<Actions Context='User'><Exec><Command>" + command + L"</Command></Exec></Actions></Task>";
        VARIANT user{};
        user.vt = VT_BSTR;
        user.bstrVal = SysAllocString(sid.c_str());
        BSTR definition = SysAllocString(xml.c_str());
        hr = folder->RegisterTask(name, definition, TASK_CREATE_OR_UPDATE, user, empty,
                                  TASK_LOGON_INTERACTIVE_TOKEN, empty, task.GetAddressOf());
        SysFreeString(definition);
        VariantClear(&user);
    }
    SysFreeString(name);
    return hr;
}

// ============================================================================
// 原生 Win11 风格设置界面
// ============================================================================
namespace SettingsUiIds {
    constexpr int CHK_ENABLE      = 3001;
    constexpr int CHK_TASKVIEW    = 3002;
    constexpr int CMB_MATERIAL    = 3015;
    constexpr int CMB_AUTOSTART   = 3003;
    constexpr int EDT_RADIUS      = 3004;
    constexpr int EDT_PADDING     = 3005;
    constexpr int EDT_MARGIN      = 3006;
    constexpr int EDT_SPEED       = 3007;
    constexpr int BTN_RESET       = 3008;
    constexpr int BTN_APPLY       = 3009;
    constexpr int BTN_CLOSE       = 3010;
    constexpr int LBL_RADIUS      = 3011;
    constexpr int LBL_PADDING     = 3012;
    constexpr int LBL_MARGIN      = 3013;
    constexpr int LBL_SPEED       = 3014;
}

static HWND  g_settingsHwnd = nullptr;
static HFONT g_settingsFont = nullptr;

static UINT GetSettingsDpi(HWND hwnd) {
    using GetDpiForWindowFn = UINT(WINAPI*)(HWND);
    static auto pGetDpiForWindow = reinterpret_cast<GetDpiForWindowFn>(
        reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForWindow")));
    if (pGetDpiForWindow && hwnd) {
        const UINT d = pGetDpiForWindow(hwnd);
        if (d > 0) return d;
    }
    if (HDC hdc = GetDC(nullptr)) {
        const int d = GetDeviceCaps(hdc, LOGPIXELSX);
        ReleaseDC(nullptr, hdc);
        if (d > 0) return static_cast<UINT>(d);
    }
    return 96;
}

static int ScalePx(int px, UINT dpi) {
    return MulDiv(px, static_cast<int>(dpi), 96);
}

static void LayoutSettingsControls(HWND hwnd, UINT dpi) {
    if (g_settingsFont) {
        DeleteObject(g_settingsFont);
        g_settingsFont = nullptr;
    }
    LOGFONTW lf{};
    lf.lfHeight = -ScalePx(15, dpi);
    lf.lfWeight = FW_NORMAL;
    lf.lfCharSet = DEFAULT_CHARSET;
    wcscpy_s(lf.lfFaceName, L"Microsoft YaHei UI");
    g_settingsFont = CreateFontIndirectW(&lf);

    auto place = [&](int id, int x, int y, int w, int h) {
        HWND c = GetDlgItem(hwnd, id);
        if (!c) return;
        if (g_settingsFont) SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(g_settingsFont), TRUE);
        MoveWindow(c, ScalePx(x, dpi), ScalePx(y, dpi), ScalePx(w, dpi), ScalePx(h, dpi), TRUE);
    };

    place(SettingsUiIds::CHK_ENABLE,    24,  20, 320, 26);
    place(SettingsUiIds::CHK_TASKVIEW,  24,  52, 336, 26);
    place(SettingsUiIds::CMB_AUTOSTART, 24,  84, 322, 120);
    place(SettingsUiIds::CMB_MATERIAL,  24, 112, 322, 160);

    place(SettingsUiIds::LBL_RADIUS,    24, 159, 224, 24);
    place(SettingsUiIds::EDT_RADIUS,   260, 156,  86, 26);

    place(SettingsUiIds::LBL_PADDING,   24, 195, 224, 24);
    place(SettingsUiIds::EDT_PADDING,  260, 192,  86, 26);

    place(SettingsUiIds::LBL_MARGIN,    24, 231, 224, 24);
    place(SettingsUiIds::EDT_MARGIN,   260, 228,  86, 26);

    place(SettingsUiIds::LBL_SPEED,     24, 267, 224, 24);
    place(SettingsUiIds::EDT_SPEED,    260, 264,  86, 26);

    place(SettingsUiIds::BTN_RESET,     24, 313,  92, 32);
    place(SettingsUiIds::BTN_APPLY,    142, 313, 108, 32);
    place(SettingsUiIds::BTN_CLOSE,    262, 313,  84, 32);
}

static void SyncSettingsControlsFromConfig(HWND hwnd) {
    const bool enabled = TaskbarBeautifier::s_instance && TaskbarBeautifier::s_instance->IsEnabled();
    SendDlgItemMessageW(hwnd, SettingsUiIds::CHK_ENABLE, BM_SETCHECK, enabled ? BST_CHECKED : BST_UNCHECKED, 0);
    SendDlgItemMessageW(hwnd, SettingsUiIds::CHK_TASKVIEW, BM_SETCHECK, g_config.enableTaskViewClick ? BST_CHECKED : BST_UNCHECKED, 0);
    SendDlgItemMessageW(hwnd, SettingsUiIds::CMB_MATERIAL, CB_SETCURSEL, g_materialMode, 0);


    SetDlgItemInt(hwnd, SettingsUiIds::EDT_RADIUS, static_cast<UINT>(std::lround(g_config.dockCornerRadius)), FALSE);
    SetDlgItemInt(hwnd, SettingsUiIds::EDT_PADDING, static_cast<UINT>(std::lround(g_config.islandPaddingLeft)), FALSE);
    SetDlgItemInt(hwnd, SettingsUiIds::EDT_MARGIN, static_cast<UINT>(std::lround(g_config.dockMarginTop)), FALSE);
    SetDlgItemInt(hwnd, SettingsUiIds::EDT_SPEED, static_cast<UINT>(g_config.animSpeedPct), FALSE);
}

static bool SelectMaterial(HWND owner, int material) {
    const int previous = g_materialMode;
    g_materialMode = material;
    if (ApplyMaterialMode()) return true;
    g_materialMode = previous;
    MessageBoxW(owner, L"无法启动或更新随附的 TranslucentTB 材质组件。", L"BeautyBar", MB_OK | MB_ICONWARNING);
    return false;
}

static void ApplySettingsFromControls(HWND hwnd) {
    BOOL ok = FALSE;
    const int radius  = std::clamp<int>(static_cast<int>(GetDlgItemInt(hwnd, SettingsUiIds::EDT_RADIUS, &ok, FALSE)), 2, 20);
    const int pad     = std::clamp<int>(static_cast<int>(GetDlgItemInt(hwnd, SettingsUiIds::EDT_PADDING, &ok, FALSE)), 2, 24);
    const int margin  = std::clamp<int>(static_cast<int>(GetDlgItemInt(hwnd, SettingsUiIds::EDT_MARGIN, &ok, FALSE)), 0, 8);
    const int speed   = std::clamp<int>(static_cast<int>(GetDlgItemInt(hwnd, SettingsUiIds::EDT_SPEED, &ok, FALSE)), 50, 150);

    g_config.dockCornerRadius    = static_cast<float>(radius);
    g_config.islandPaddingLeft   = static_cast<float>(pad);
    g_config.islandPaddingRight  = static_cast<float>(pad);
    g_config.dockMarginTop       = static_cast<float>(margin);
    g_config.dockMarginBottom    = static_cast<float>(margin);
    g_config.animSpeedPct        = speed;
    g_config.enableTaskViewClick = (SendDlgItemMessageW(hwnd, SettingsUiIds::CHK_TASKVIEW, BM_GETCHECK, 0, 0) == BST_CHECKED);

    const LRESULT material = SendDlgItemMessageW(hwnd, SettingsUiIds::CMB_MATERIAL, CB_GETCURSEL, 0, 0);
    if (material >= 0 && material <= kDewGlassMaterial) SelectMaterial(hwnd, static_cast<int>(material));
    const LRESULT startup = SendDlgItemMessageW(hwnd, SettingsUiIds::CMB_AUTOSTART, CB_GETCURSEL, 0, 0);
    const bool priorityEnabled = SUCCEEDED(PriorityStartupTask(-1));
    HRESULT startupResult = S_OK;
    if (startup == 2) {
        if (!priorityEnabled) startupResult = PriorityStartupTask(1);
        if (SUCCEEDED(startupResult)) SetAutoStartEnabled(false);
    } else if (startup == 0 || startup == 1) {
        if (priorityEnabled) startupResult = PriorityStartupTask(0);
        if (SUCCEEDED(startupResult)) SetAutoStartEnabled(startup == 1);
    }
    if (FAILED(startupResult)) {
        PostMessageW(hwnd, AppIds::WM_READ_STARTUP, 0, 0);
        MessageBoxW(hwnd, L"任务计划程序无法保存启动方式，已保留原有设置。", L"BeautyBar", MB_OK | MB_ICONWARNING);
    }
    SaveConfigToIni();
    SyncSettingsControlsFromConfig(hwnd);

    const bool wantEnabled = (SendDlgItemMessageW(hwnd, SettingsUiIds::CHK_ENABLE, BM_GETCHECK, 0, 0) == BST_CHECKED);
    if (TaskbarBeautifier::s_instance) {
        if (TaskbarBeautifier::s_instance->IsEnabled() != wantEnabled) {
            TaskbarBeautifier::s_instance->ToggleEnabled();
        } else if (wantEnabled) {
            TaskbarBeautifier::s_instance->RequestAsyncRefresh(true, true);
        }
    }
}

static LRESULT CALLBACK SettingsWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_CREATE: {
        const HINSTANCE hInst = reinterpret_cast<LPCREATESTRUCTW>(lParam)->hInstance;
        auto addCtrl = [&](const wchar_t* cls, const wchar_t* text, DWORD style, int id) {
            CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | style,
                            0, 0, 10, 10, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), hInst, nullptr);
        };

        addCtrl(L"BUTTON", L"启用 BeautyBar 任务栏悬浮美化", BS_AUTOCHECKBOX | WS_TABSTOP, SettingsUiIds::CHK_ENABLE);
        addCtrl(L"BUTTON", L"点击透明空白区域打开任务视图 (Win+Tab)", BS_AUTOCHECKBOX | WS_TABSTOP, SettingsUiIds::CHK_TASKVIEW);
        addCtrl(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, SettingsUiIds::CMB_MATERIAL);
        for (const wchar_t* name : kMaterialNames) {
            const std::wstring label = std::wstring(L"Dock 内材质：") + name;
            SendDlgItemMessageW(hwnd, SettingsUiIds::CMB_MATERIAL, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label.c_str()));
        }
        addCtrl(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, SettingsUiIds::CMB_AUTOSTART);
        for (const wchar_t* option : {L"开机启动：关闭", L"开机启动：普通", L"开机启动：登录时优先"}) {
            SendDlgItemMessageW(hwnd, SettingsUiIds::CMB_AUTOSTART, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(option));
        }

        addCtrl(L"STATIC", L"Dock 圆角半径 (2 ~ 20 px):", SS_LEFT, SettingsUiIds::LBL_RADIUS);
        addCtrl(L"EDIT", L"8", WS_BORDER | ES_NUMBER | ES_CENTER | WS_TABSTOP, SettingsUiIds::EDT_RADIUS);

        addCtrl(L"STATIC", L"胶囊左右留白 (2 ~ 24 px):", SS_LEFT, SettingsUiIds::LBL_PADDING);
        addCtrl(L"EDIT", L"8", WS_BORDER | ES_NUMBER | ES_CENTER | WS_TABSTOP, SettingsUiIds::EDT_PADDING);

        addCtrl(L"STATIC", L"上下悬浮留白 (0 ~ 8 px):", SS_LEFT, SettingsUiIds::LBL_MARGIN);
        addCtrl(L"EDIT", L"2", WS_BORDER | ES_NUMBER | ES_CENTER | WS_TABSTOP, SettingsUiIds::EDT_MARGIN);

        addCtrl(L"STATIC", L"动画速度倍率 (50 ~ 150 %):", SS_LEFT, SettingsUiIds::LBL_SPEED);
        addCtrl(L"EDIT", L"100", WS_BORDER | ES_NUMBER | ES_CENTER | WS_TABSTOP, SettingsUiIds::EDT_SPEED);

        addCtrl(L"BUTTON", L"恢复默认", BS_PUSHBUTTON | WS_TABSTOP, SettingsUiIds::BTN_RESET);
        addCtrl(L"BUTTON", L"应用并保存", BS_DEFPUSHBUTTON | WS_TABSTOP, SettingsUiIds::BTN_APPLY);
        addCtrl(L"BUTTON", L"关闭", BS_PUSHBUTTON | WS_TABSTOP, SettingsUiIds::BTN_CLOSE);

        LayoutSettingsControls(hwnd, GetSettingsDpi(hwnd));
        SyncSettingsControlsFromConfig(hwnd);
        EnableWindow(GetDlgItem(hwnd, SettingsUiIds::CMB_AUTOSTART), FALSE);
        PostMessageW(hwnd, AppIds::WM_READ_STARTUP, 0, 0);
        return 0;
    }

    case AppIds::WM_READ_STARTUP:
        SendDlgItemMessageW(hwnd, SettingsUiIds::CMB_AUTOSTART, CB_SETCURSEL, SUCCEEDED(PriorityStartupTask(-1)) ? 2 : (IsAutoStartEnabled() ? 1 : 0), 0);
        EnableWindow(GetDlgItem(hwnd, SettingsUiIds::CMB_AUTOSTART), TRUE);
        return 0;

    case WM_DPICHANGED: {
        const UINT newDpi = HIWORD(wParam);
        const RECT* prcNew = reinterpret_cast<const RECT*>(lParam);
        if (prcNew) {
            SetWindowPos(hwnd, nullptr,
                         prcNew->left, prcNew->top,
                         prcNew->right - prcNew->left,
                         prcNew->bottom - prcNew->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
        }
        LayoutSettingsControls(hwnd, newDpi);
        return 0;
    }

    case WM_COMMAND:
        switch (LOWORD(wParam)) {
        case SettingsUiIds::BTN_APPLY:
            ApplySettingsFromControls(hwnd);
            break;
        case SettingsUiIds::BTN_RESET: {
            const TransitionConfig def{};
            g_config.dockCornerRadius    = def.dockCornerRadius;
            g_config.islandPaddingLeft   = def.islandPaddingLeft;
            g_config.islandPaddingRight  = def.islandPaddingRight;
            g_config.dockMarginTop       = def.dockMarginTop;
            g_config.dockMarginBottom    = def.dockMarginBottom;
            g_config.animSpeedPct        = def.animSpeedPct;
            g_config.enableTaskViewClick = def.enableTaskViewClick;
            SaveConfigToIni();
            SyncSettingsControlsFromConfig(hwnd);
            SendMessageW(hwnd, AppIds::WM_READ_STARTUP, 0, 0);
            if (TaskbarBeautifier::s_instance && TaskbarBeautifier::s_instance->IsEnabled()) {
                TaskbarBeautifier::s_instance->RequestAsyncRefresh(true, true);
            }
            break;
        }
        case SettingsUiIds::BTN_CLOSE:
            DestroyWindow(hwnd);
            break;
        }
        return 0;

    case WM_DESTROY:
        if (g_settingsFont) {
            DeleteObject(g_settingsFont);
            g_settingsFont = nullptr;
        }
        g_settingsHwnd = nullptr;
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

static void ShowSettingsWindow(HINSTANCE hInstance) {
    if (g_settingsHwnd && IsWindow(g_settingsHwnd)) {
        ShowWindow(g_settingsHwnd, SW_RESTORE);
        SetForegroundWindow(g_settingsHwnd);
        return;
    }

    constexpr wchar_t kSettingsClass[] = L"BeautyBarSettingsWndClass";
    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(WNDCLASSEXW);
    wc.lpfnWndProc   = SettingsWndProc;
    wc.hInstance     = hInstance;
    wc.hIcon         = LoadIconW(hInstance, MAKEINTRESOURCEW(AppIds::IDI_APPICON));
    wc.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    wc.lpszClassName = kSettingsClass;
    RegisterClassExW(&wc);

    const UINT dpi = GetSettingsDpi(FindWindowW(L"Shell_TrayWnd", nullptr));
    constexpr DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    constexpr DWORD exStyle = WS_EX_APPWINDOW;
    RECT rc{ 0, 0, ScalePx(374, dpi), ScalePx(365, dpi) };
    using AdjustWindowRectExForDpiFn = BOOL(WINAPI*)(LPRECT, DWORD, BOOL, DWORD, UINT);
    if (auto pAdjustDpi = reinterpret_cast<AdjustWindowRectExForDpiFn>(
            reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"user32.dll"), "AdjustWindowRectExForDpi")))) {
        pAdjustDpi(&rc, style, FALSE, exStyle, dpi);
    } else {
        AdjustWindowRectEx(&rc, style, FALSE, exStyle);
    }
    const int w = rc.right - rc.left;
    const int h = rc.bottom - rc.top;
    const int sx = GetSystemMetrics(SM_CXSCREEN);
    const int sy = GetSystemMetrics(SM_CYSCREEN);
    g_settingsHwnd = CreateWindowExW(
        exStyle, kSettingsClass, L"BeautyBar 设置",
        style,
        (sx - w) / 2, (sy - h) / 2, w, h,
        nullptr, nullptr, hInstance, nullptr);
    if (g_settingsHwnd) {
        const DWORD roundPref = 2; // DWMWCP_ROUND
        DwmSetWindowAttribute(g_settingsHwnd, 33, &roundPref, sizeof(roundPref));
        ShowWindow(g_settingsHwnd, SW_SHOW);
        UpdateWindow(g_settingsHwnd);
    }
}

// ============================================================================
// 系统托盘图标与后台消息窗口
// ============================================================================
static NOTIFYICONDATAW g_nid{};
static UINT g_wmTaskbarCreated = 0;
static HINSTANCE g_hInst = nullptr;

static void AddTrayIcon(HWND hwnd) {
    ZeroMemory(&g_nid, sizeof(g_nid));
    g_nid.cbSize = sizeof(NOTIFYICONDATAW);
    g_nid.hWnd = hwnd;
    g_nid.uID = AppIds::TRAY_ICON_UID;
    g_nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    g_nid.uCallbackMessage = AppIds::WM_TRAYICON;
    HICON hIcon = LoadIconW(g_hInst, MAKEINTRESOURCEW(AppIds::IDI_APPICON));
    g_nid.hIcon = hIcon ? hIcon : LoadIconW(nullptr, IDI_APPLICATION);
    wcscpy_s(g_nid.szTip, L"BeautyBar 任务栏美化（双击打开设置）");
    Shell_NotifyIconW(NIM_ADD, &g_nid);
}

static void RemoveTrayIcon() {
    if (g_nid.hWnd) {
        Shell_NotifyIconW(NIM_DELETE, &g_nid);
        ZeroMemory(&g_nid, sizeof(g_nid));
    }
}

static void ShowTrayContextMenu(HWND hwnd) {
    HMENU hMenu = CreatePopupMenu();
    if (!hMenu) return;

    const bool enabled = TaskbarBeautifier::s_instance && TaskbarBeautifier::s_instance->IsEnabled();
    AppendMenuW(hMenu, MF_STRING, AppIds::CMD_OPEN_SETTINGS, L"打开设置...");
    SetMenuDefaultItem(hMenu, AppIds::CMD_OPEN_SETTINGS, FALSE);
    AppendMenuW(hMenu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(hMenu, MF_STRING | (enabled ? MF_CHECKED : MF_UNCHECKED),
                AppIds::CMD_TOGGLE_ENABLE, L"启用任务栏美化");
    HMENU materials = CreatePopupMenu();
    if (materials) {
        for (UINT i = 0; i < ARRAYSIZE(kMaterialNames); ++i) {
            AppendMenuW(materials, MF_STRING, AppIds::CMD_MATERIAL_FIRST + i, kMaterialNames[i]);
        }
        CheckMenuRadioItem(materials, AppIds::CMD_MATERIAL_FIRST, AppIds::CMD_MATERIAL_FIRST + kDewGlassMaterial,
                           AppIds::CMD_MATERIAL_FIRST + g_materialMode, MF_BYCOMMAND);
        if (!AppendMenuW(hMenu, MF_POPUP, reinterpret_cast<UINT_PTR>(materials), L"Dock 材质")) DestroyMenu(materials);
    }
    AppendMenuW(hMenu, MF_STRING | (g_config.enableTaskViewClick ? MF_CHECKED : MF_UNCHECKED),
                AppIds::CMD_TASKVIEW_CLICK, L"点击空白处打开任务视图");
    AppendMenuW(hMenu, MF_STRING, AppIds::CMD_FORCE_REFRESH, L"立即刷新布局");
    AppendMenuW(hMenu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(hMenu, MF_STRING, AppIds::CMD_EXIT, L"退出并恢复任务栏");

    POINT pt{};
    GetCursorPos(&pt);

    SetForegroundWindow(hwnd);
    TrackPopupMenu(hMenu, TPM_RIGHTBUTTON | TPM_BOTTOMALIGN, pt.x, pt.y, 0, hwnd, nullptr);
    PostMessageW(hwnd, WM_NULL, 0, 0);

    DestroyMenu(hMenu);
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (g_wmTaskbarCreated != 0 && msg == g_wmTaskbarCreated) {
        ApplyMaterialMode();
        AddTrayIcon(hwnd);
        if (TaskbarBeautifier::s_instance) {
            TaskbarBeautifier::s_instance->OnTaskbarRecreated();
        }
        return 0;
    }

    switch (msg) {
    case AppIds::WM_UIA_UPDATED:
        if (TaskbarBeautifier::s_instance) {
            TaskbarBeautifier::s_instance->OnUiaSnapshotReady();
        }
        return 0;

    case AppIds::WM_OPEN_TASKVIEW:
        TaskbarBeautifier::TriggerTaskView();
        return 0;

    case AppIds::WM_TRAYICON:
        if (LOWORD(lParam) == WM_RBUTTONUP || LOWORD(lParam) == WM_CONTEXTMENU) {
            ShowTrayContextMenu(hwnd);
        } else if (LOWORD(lParam) == WM_LBUTTONDBLCLK) {
            ShowSettingsWindow(g_hInst);
        }
        return 0;

    case WM_COMMAND:
        if (LOWORD(wParam) >= AppIds::CMD_MATERIAL_FIRST &&
            LOWORD(wParam) <= AppIds::CMD_MATERIAL_FIRST + kDewGlassMaterial) {
            if (SelectMaterial(hwnd, LOWORD(wParam) - AppIds::CMD_MATERIAL_FIRST)) {
                SaveConfigToIni();
                if (g_settingsHwnd) SendDlgItemMessageW(g_settingsHwnd, SettingsUiIds::CMB_MATERIAL, CB_SETCURSEL, g_materialMode, 0);
                if (TaskbarBeautifier::s_instance) TaskbarBeautifier::s_instance->OnGlassRefresh();
            }
            return 0;
        }
        switch (LOWORD(wParam)) {
        case AppIds::CMD_OPEN_SETTINGS:
            ShowSettingsWindow(g_hInst);
            break;
        case AppIds::CMD_TOGGLE_ENABLE:
            if (TaskbarBeautifier::s_instance) {
                TaskbarBeautifier::s_instance->ToggleEnabled();
                if (g_settingsHwnd) CheckDlgButton(g_settingsHwnd, SettingsUiIds::CHK_ENABLE,
                    TaskbarBeautifier::s_instance->IsEnabled() ? BST_CHECKED : BST_UNCHECKED);
            }
            break;
        case AppIds::CMD_TASKVIEW_CLICK:
            g_config.enableTaskViewClick = !g_config.enableTaskViewClick;
            if (g_settingsHwnd) CheckDlgButton(g_settingsHwnd, SettingsUiIds::CHK_TASKVIEW,
                g_config.enableTaskViewClick ? BST_CHECKED : BST_UNCHECKED);
            SaveConfigToIni();
            break;
        case AppIds::CMD_FORCE_REFRESH:
            if (TaskbarBeautifier::s_instance) {
                TaskbarBeautifier::s_instance->RequestAsyncRefresh(true);
            }
            break;
        case AppIds::CMD_EXIT:
            if (g_settingsHwnd && IsWindow(g_settingsHwnd)) {
                DestroyWindow(g_settingsHwnd);
            }
            DestroyWindow(hwnd);
            break;
        }
        return 0;

    case WM_TIMER:
        if (wParam == AppIds::TIMER_ANIMATION) {
            if (TaskbarBeautifier::s_instance) {
                TaskbarBeautifier::s_instance->OnAnimationTick();
            }
        } else if (wParam == AppIds::TIMER_STABILITY) {
            if (TaskbarBeautifier::s_instance) {
                TaskbarBeautifier::s_instance->OnStabilityCheckTick();
            }
        } else if (wParam == AppIds::TIMER_GLASS_REFRESH) {
            if (TaskbarBeautifier::s_instance) TaskbarBeautifier::s_instance->OnGlassRefresh();
        } else if (wParam == AppIds::TIMER_FALLBACK) {
            if (TaskbarBeautifier::s_instance) {
                TaskbarBeautifier::s_instance->RequestAsyncRefresh(false, false);
            }
        }
        return 0;

    case WM_DISPLAYCHANGE:
    case WM_SETTINGCHANGE:
        if (TaskbarBeautifier::s_instance) {
            TaskbarBeautifier::s_instance->RefreshThemeState();
            TaskbarBeautifier::s_instance->RequestAsyncRefresh(true, true);
        }
        return 0;

    case WM_ENDSESSION:
        if (wParam && TaskbarBeautifier::s_instance) {
            TaskbarBeautifier::s_instance->RestoreAllTaskbars();
        }
        return 0;

    case WM_DESTROY:
        RemoveTrayIcon();
        if (TaskbarBeautifier::s_instance) {
            TaskbarBeautifier::s_instance->Shutdown();
        }
        PostQuitMessage(0);
        return 0;

    default:
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
}

// ============================================================================
// 程序入口 (Windows 子系统，后台静默无控制台窗口)
// ============================================================================
int WINAPI wWinMain(
    HINSTANCE hInstance,
    HINSTANCE /*hPrevInstance*/,
    LPWSTR /*lpCmdLine*/,
    int /*nCmdShow*/) {
    HANDLE hMutex = CreateMutexW(nullptr, TRUE, AppIds::kMutexSingleInstance);
    if (!hMutex || GetLastError() == ERROR_ALREADY_EXISTS) {
        if (hMutex) CloseHandle(hMutex);
        return 0;
    }

    using SetProcessDpiAwarenessContextFn = BOOL(WINAPI*)(DPI_AWARENESS_CONTEXT);
    if (auto pSetDpi = reinterpret_cast<SetProcessDpiAwarenessContextFn>(
            reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetProcessDpiAwarenessContext")))) {
        pSetDpi(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    }

    HRESULT hrCom = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(hrCom)) {
        CloseHandle(hMutex);
        return -1;
    }

    LoadConfigFromIni();
    g_hInst = hInstance;

    g_wmTaskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");

    constexpr wchar_t kWndClass[] = L"BeautyBarHiddenWnd";
    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(WNDCLASSEXW);
    wc.lpfnWndProc   = WndProc;
    wc.hInstance     = hInstance;
    wc.lpszClassName = kWndClass;
    RegisterClassExW(&wc);

    HWND hwnd = CreateWindowExW(
        0, kWndClass, L"BeautyBar",
        WS_OVERLAPPED, 0, 0, 0, 0,
        nullptr, nullptr, hInstance, nullptr);

    if (!hwnd) {
        CoUninitialize();
        CloseHandle(hMutex);
        return -1;
    }

    StartMaterialBackend();
    TaskbarBeautifier beautifier;
    TaskbarBeautifier::s_instance = &beautifier;

    if (!beautifier.Initialize(hwnd, hInstance)) {
        DestroyWindow(hwnd);
        StopMaterialBackend();
        CoUninitialize();
        CloseHandle(hMutex);
        return -1;
    }

    AddTrayIcon(hwnd);

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    TaskbarBeautifier::s_instance = nullptr;
    CoUninitialize();
    StopMaterialBackend();
    CloseHandle(hMutex);
    return static_cast<int>(msg.wParam);
}
