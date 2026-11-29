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
#include <UIAutomation.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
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
    UINT  openExpandDurationMs = 180; // 打开应用第二阶段右侧展开时长 (ms)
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
    constexpr UINT TIMER_FALLBACK    = 2;
    constexpr UINT TIMER_ANIMATION   = 3;
    constexpr UINT TIMER_STABILITY   = 4;
    constexpr UINT TRAY_ICON_UID     = 1001;

    constexpr UINT CMD_OPEN_SETTINGS = 2000;
    constexpr UINT CMD_TOGGLE_ENABLE = 2001;
    constexpr UINT CMD_FORCE_REFRESH = 2002;
    constexpr UINT CMD_EXIT          = 2003;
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
    bool  phase2CheckLeft   = false;
};

struct TaskbarCache {
    RECT barRect{};
    float dpiScale = 1.0f;

    IslandGroupState app;  // 应用区独立状态机
    IslandGroupState tray; // 右侧状态栏独立状态机

    std::vector<HorizontalSpan> lastAppliedRgnSpans;
    std::wstring lastAppRightmostId;

    bool initialized = false;
    bool isFullscreen = false;

    HWND    backdropHwnd = nullptr;
    HDC     backdropMemDc = nullptr;
    HBITMAP backdropDib = nullptr;
    HGDIOBJ backdropOldBmp = nullptr;
    int     dibW = 0;
    int     dibH = 0;
};

// ============================================================================
// Dock 悬浮圆角胶囊几何路径（右侧贴边时保持直角贴合屏幕）
// ============================================================================
static void AppendDockIslandToPath(
    Gdiplus::GraphicsPath& path,
    float L, float R,
    float barW, float dpiScale,
    float yTop, float yBot) {
    const float W = R - L;
    const float H = yBot - yTop;
    if (W < 4.0f || H < 4.0f) return;

    const bool flushLeft  = (L <= 0.5f);
    const bool flushRight = (R >= barW - 0.5f);

    float r = std::max(2.0f, g_config.dockCornerRadius * dpiScale);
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

        Gdiplus::GdiplusStartupInput gdiInput;
        if (Gdiplus::GdiplusStartup(&m_gdiplusToken, &gdiInput, nullptr) != Gdiplus::Ok) {
            return false;
        }

        RefreshThemeState();
        RegisterBackdropWindowClass();

        m_workerWakeEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (!m_workerWakeEvent) {
            return false;
        }
        m_workerStop.store(false, std::memory_order_release);
        m_workerThread = std::thread(&TaskbarBeautifier::WorkerThreadMain, this);

        InstallWinEventHooks();

        if (g_config.fallbackPollMs > 0) {
            SetTimer(m_msgHwnd, AppIds::TIMER_FALLBACK, g_config.fallbackPollMs, nullptr);
        }

        RequestAsyncRefresh(true);
        return true;
    }

    void Shutdown() {
        if (m_msgHwnd) {
            KillTimer(m_msgHwnd, AppIds::TIMER_FALLBACK);
            KillTimer(m_msgHwnd, AppIds::TIMER_ANIMATION);
            KillTimer(m_msgHwnd, AppIds::TIMER_STABILITY);
        }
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
        m_isLightTheme.store(QuerySystemLightTheme(), std::memory_order_release);
        RefreshSystemAnimationSettings();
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
                DestroyBackdropResources(it->second);
                it = m_caches.erase(it);
            } else {
                ++it;
            }
        }

        const ULONGLONG now = GetTickCount64();
        bool needAnimationLoop = false;
        bool needStabilityCheck = false;

        for (const auto& snap : snapshots) {
            auto& cache = m_caches[snap.hwnd];
            const bool sameRect = EqualRect(&cache.barRect, &snap.barRect) != FALSE;

            cache.barRect = snap.barRect;
            cache.dpiScale = snap.dpiScale;

            if (!cache.initialized || forceSnap || !sameRect) {
                cache.app.target = snap.appSpans;
                SyncGroupToTarget(cache.app);
                cache.app.hasPending = false;

                cache.tray.target = snap.traySpans;
                SyncGroupToTarget(cache.tray);
                cache.tray.hasPending = false;

                cache.lastAppRightmostId = snap.appRightmostId;

                cache.initialized = true;
                RenderBackdropWindow(snap.hwnd, cache);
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

            if (!needAnimationLoop) {
                UpdateBackdropZOrderAndVisibility(snap.hwnd, cache);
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

    // 严格按 Windows 系统时间轴与 Fluent cubic-bezier(0.1, 0.9, 0.2, 1.0) 驱动动画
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
                HideBackdropWindow(cache);
                continue;
            }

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
                const float e = EvalFluentBezier(u);

                for (size_t i = 0; i < count; ++i) {
                    const float sL = grp.start[i].left;
                    const float sR = grp.start[i].right;
                    const float tL = static_cast<float>(grp.target[i].left);
                    const float tR = static_cast<float>(grp.target[i].right);
                    grp.current[i].left  = sL + (tL - sL) * e;
                    grp.current[i].right = sR + (tR - sR) * e;
                }

                if (u >= 1.0f) {
                    SyncGroupToTarget(grp);
                    grp.animating = false;
                } else {
                    barMoving = true;
                }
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

            RenderBackdropWindow(hwndTaskbar, cache);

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
            DestroyBackdropResources(cache);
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
                    (grp.hasPhase2 && !grp.phase2CheckLeft) ||
                    (grp.lastMoveDir < 0 && (now - grp.lastMoveTickMs < g_config.reversalLockWindowMs));
                const bool isOpeningMove = !inCloseLock && (
                    ((curW > refW + 2) && (newR > refR + 2)) ||
                    ((newL < refL - 2) && (std::abs(newR - refR) <= 2) && (grp.lastMoveDir >= 0)));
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
                    grp.phase2CheckLeft = false;
                    grp.lastMoveDir = newDir;
                    grp.lastMoveTickMs = now;
                    needAnim = grp.animating;
                    if (!m_sysAnimEnabled) {
                        grp.pending = newSpans;
                        CommitGroupPending(grp, 0.0f);
                    }
                    return;
                }

                // 打开应用两段式：先锁右边界将左边界直接左移至 newL，再将右边界展开至 newR
                if (newDir > 0 && newL < oldL - 2 && newR > oldR + 2) {
                    grp.pending = { { newL, oldR } };
                    CommitGroupPending(grp, g_config.ScaledSec(g_config.phase1DurationMs));
                    grp.phase2Target = newSpans;
                    grp.phase2DurationSec = g_config.ScaledSec(g_config.openExpandDurationMs);
                    grp.hasPhase2 = m_sysAnimEnabled;
                    grp.phase2CheckLeft = true;
                    grp.lastMoveDir = newDir;
                    grp.lastMoveTickMs = now;
                    needAnim = grp.animating;
                    if (!m_sysAnimEnabled) {
                        grp.pending = newSpans;
                        CommitGroupPending(grp, 0.0f);
                    }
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

    static bool QuerySystemLightTheme() {
        DWORD value = 0;
        DWORD size = sizeof(value);
        LSTATUS st = RegGetValueW(
            HKEY_CURRENT_USER,
            L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
            L"SystemUsesLightTheme",
            RRF_RT_REG_DWORD,
            nullptr,
            &value,
            &size);
        return (st == ERROR_SUCCESS && value != 0);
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
                Sleep(g_config.workerCoalesceMs);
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

            CollectSplitSpansWorker(uia, cond, cacheReq, hwndTaskbar, barRect, dpiScale, snap);
            if (snap.appSpans.empty() && snap.traySpans.empty()) continue;

            result.push_back(std::move(snap));
        }

        return result;
    }

    struct RawItem {
        int left = 0;
        int right = 0;
        std::wstring id;
        std::wstring desc;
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

        auto tryAddItemRect = [&](const RECT& rc, bool enforceMaxW, const std::wstring& id, const std::wstring& desc) {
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
                rawItems.push_back({ localLeft, localRight, id, desc });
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

                        wchar_t buf[256]{};
                        swprintf(buf, 256, L"%ls|%ls[%ld,%ld]",
                                 bCls ? bCls : L"", bName ? bName : L"",
                                 rc.left - barRect.left, rc.right - barRect.left);
                        if (bCls) SysFreeString(bCls);
                        if (bName) SysFreeString(bName);

                        tryAddItemRect(rc, true, idBuf, buf);
                    }
                }
            }
        }

        if (!hasRightTrayItems) {
            if (HWND trayNotify = FindWindowExW(hwndTaskbar, nullptr, L"TrayNotifyWnd", nullptr)) {
                if (IsWindowVisible(trayNotify)) {
                    RECT trayRc{};
                    if (GetWindowRect(trayNotify, &trayRc)) {
                        tryAddItemRect(trayRc, false, L"TrayNotifyWnd", L"TrayNotifyWnd");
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
            std::wstring leftDesc;
            std::wstring rightId;
        };
        std::vector<Cluster> merged;
        for (const auto& item : rawItems) {
            if (merged.empty() || item.left - merged.back().right > mergeGap) {
                merged.push_back({ item.left, item.right, item.desc, item.id });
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

        if (cache.backdropMemDc && cache.backdropDib && cache.dibW == barW && cache.dibH == barH) {
            return true;
        }

        if (cache.backdropMemDc && cache.backdropOldBmp) {
            SelectObject(cache.backdropMemDc, cache.backdropOldBmp);
            cache.backdropOldBmp = nullptr;
        }
        if (cache.backdropDib) {
            DeleteObject(cache.backdropDib);
            cache.backdropDib = nullptr;
        }
        if (!cache.backdropMemDc) {
            cache.backdropMemDc = CreateCompatibleDC(hdcScreen);
            if (!cache.backdropMemDc) return false;
        }

        BITMAPINFO bmi{};
        bmi.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth       = barW;
        bmi.bmiHeader.biHeight      = -barH;
        bmi.bmiHeader.biPlanes      = 1;
        bmi.bmiHeader.biBitCount    = 32;
        bmi.bmiHeader.biCompression = BI_RGB;

        void* bits = nullptr;
        cache.backdropDib = CreateDIBSection(hdcScreen, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
        if (!cache.backdropDib) return false;

        cache.backdropOldBmp = SelectObject(cache.backdropMemDc, cache.backdropDib);
        cache.dibW = barW;
        cache.dibH = barH;
        return true;
    }

    static void HideBackdropWindow(TaskbarCache& cache) {
        if (cache.backdropHwnd && IsWindow(cache.backdropHwnd) && IsWindowVisible(cache.backdropHwnd)) {
            ShowWindow(cache.backdropHwnd, SW_HIDE);
        }
    }

    static void DestroyBackdropResources(TaskbarCache& cache) {
        if (cache.backdropHwnd && IsWindow(cache.backdropHwnd)) {
            DestroyWindow(cache.backdropHwnd);
        }
        cache.backdropHwnd = nullptr;

        if (cache.backdropMemDc && cache.backdropOldBmp) {
            SelectObject(cache.backdropMemDc, cache.backdropOldBmp);
            cache.backdropOldBmp = nullptr;
        }
        if (cache.backdropDib) {
            DeleteObject(cache.backdropDib);
            cache.backdropDib = nullptr;
        }
        if (cache.backdropMemDc) {
            DeleteDC(cache.backdropMemDc);
            cache.backdropMemDc = nullptr;
        }
        cache.dibW = 0;
        cache.dibH = 0;
    }

    void UpdateBackdropZOrderAndVisibility(HWND hwndTaskbar, TaskbarCache& cache) {
        const bool prevFs = cache.isFullscreen;
        cache.isFullscreen = IsMonitorFullscreenOccupied(hwndTaskbar);
        if (cache.isFullscreen) {
            HideBackdropWindow(cache);
            return;
        }
        if (prevFs || !cache.backdropHwnd || !IsWindow(cache.backdropHwnd)) {
            RenderBackdropWindow(hwndTaskbar, cache);
            return;
        }
        SetWindowPos(
            cache.backdropHwnd, HWND_TOPMOST,
            cache.barRect.left, cache.barRect.top,
            cache.barRect.right - cache.barRect.left,
            cache.barRect.bottom - cache.barRect.top,
            SWP_NOACTIVATE | SWP_SHOWWINDOW);
    }

    HRGN BuildDockRegionFromAnimated(
        int barW, int barH,
        const std::vector<AnimatedSpan>& spans,
        float dpiScale) const {
        Gdiplus::GraphicsPath path(Gdiplus::FillModeWinding);

        const float W        = static_cast<float>(barW);
        const float H        = static_cast<float>(barH);
        const float rgnInset = 0.5f * dpiScale;
        const float yTop     = std::clamp(g_config.dockMarginTop * dpiScale, 0.0f, H * 0.20f) + rgnInset;
        const float yBot     = H - std::clamp(g_config.dockMarginBottom * dpiScale, 0.0f, H * 0.20f) - rgnInset;

        for (const auto& s : spans) {
            float L = std::clamp(std::round(s.left),  0.0f, W);
            float R = std::clamp(std::round(s.right), 0.0f, W);
            if (L > 0.5f)     L += rgnInset;
            if (R < W - 0.5f) R -= rgnInset;
            if (R - L < 4.0f) continue;
            AppendDockIslandToPath(path, L, R, W, dpiScale, yTop, yBot);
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
    void RenderBackdropWindow(HWND hwndTaskbar, TaskbarCache& cache) {
        cache.isFullscreen = IsMonitorFullscreenOccupied(hwndTaskbar);
        if (cache.isFullscreen) {
            HideBackdropWindow(cache);
            return;
        }

        const int barW = cache.barRect.right - cache.barRect.left;
        const int barH = cache.barRect.bottom - cache.barRect.top;
        if (barW <= 0 || barH <= 0) return;

        // 合并应用区与状态栏区的当前动画帧
        std::vector<AnimatedSpan> allAnimated;
        allAnimated.reserve(cache.app.current.size() + cache.tray.current.size());
        allAnimated.insert(allAnimated.end(), cache.app.current.begin(), cache.app.current.end());
        allAnimated.insert(allAnimated.end(), cache.tray.current.begin(), cache.tray.current.end());
        if (allAnimated.empty()) return;

        std::vector<HorizontalSpan> roundedSpans;
        roundedSpans.reserve(allAnimated.size());
        for (const auto& s : allAnimated) {
            roundedSpans.push_back({
                static_cast<int>(std::lround(s.left)),
                static_cast<int>(std::lround(s.right))
            });
        }
        const bool isFullBar = (roundedSpans.size() == 1 &&
                                roundedSpans[0].left <= 0 &&
                                roundedSpans[0].right >= barW);
        if (!(roundedSpans == cache.lastAppliedRgnSpans)) {
            if (isFullBar) {
                SetWindowRgn(hwndTaskbar, nullptr, FALSE);
            } else {
                HRGN hrgn = BuildDockRegionFromAnimated(barW, barH, allAnimated, cache.dpiScale);
                if (hrgn) {
                    if (SetWindowRgn(hwndTaskbar, hrgn, FALSE) == 0) {
                        DeleteObject(hrgn);
                    }
                }
            }
            cache.lastAppliedRgnSpans = std::move(roundedSpans);
        }
        if (isFullBar) {
            HideBackdropWindow(cache);
            return;
        }

        HDC hdcScreen = GetDC(nullptr);
        if (!hdcScreen) return;

        if (!EnsureBackdropDib(cache, hdcScreen, barW, barH)) {
            ReleaseDC(nullptr, hdcScreen);
            return;
        }

        {
            Gdiplus::Graphics g(cache.backdropMemDc);
            g.SetSmoothingMode(Gdiplus::SmoothingModeHighQuality);
            g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);
            g.SetCompositingMode(Gdiplus::CompositingModeSourceCopy);
            g.Clear(Gdiplus::Color(0, 0, 0, 0));
            g.SetCompositingMode(Gdiplus::CompositingModeSourceOver);

            const float W    = static_cast<float>(barW);
            const float H    = static_cast<float>(barH);
            const float yTop = std::clamp(g_config.dockMarginTop * cache.dpiScale, 0.0f, H * 0.20f);
            const float yBot = H - std::clamp(g_config.dockMarginBottom * cache.dpiScale, 0.0f, H * 0.20f);

            const bool lightTheme = m_isLightTheme.load(std::memory_order_acquire);

            const Gdiplus::Color aaBlendColor = lightTheme
                ? Gdiplus::Color(195, 243, 246, 251)
                : Gdiplus::Color(195, 32, 34, 38);
            Gdiplus::Pen aaBlendPen(aaBlendColor, 1.6f * cache.dpiScale);
            aaBlendPen.SetLineJoin(Gdiplus::LineJoinRound);

            const Gdiplus::Color borderColor = lightTheme
                ? Gdiplus::Color(48, 0, 0, 0)
                : Gdiplus::Color(68, 255, 255, 255);
            Gdiplus::Pen borderPen(borderColor, 1.0f * cache.dpiScale);
            borderPen.SetLineJoin(Gdiplus::LineJoinRound);

            // 绘制抗锯齿 Dock 轮廓（先以同色羽化描边平滑 1-bit HRGN 锯齿，再叠加微细玻璃边框）
            for (const auto& s : allAnimated) {
                const float L = std::clamp(s.left,  0.0f, W);
                const float R = std::clamp(s.right, 0.0f, W);
                const float spanW = R - L;
                const float spanH = yBot - yTop;
                if (spanW < 4.0f || spanH < 4.0f) continue;

                float r = std::max(2.0f, g_config.dockCornerRadius * cache.dpiScale);
                r = std::min(r, spanH * 0.48f);
                r = std::min(r, spanW * 0.45f);
                const float d = r * 2.0f;

                const float inset = 0.5f * cache.dpiScale;
                const float yt = yTop + inset;
                const float yb = yBot - inset;
                const bool flushLeft  = (L <= 0.5f);
                const bool flushRight = (R >= W - 0.5f);

                Gdiplus::GraphicsPath rimPath;
                if (flushRight && !flushLeft) {
                    // 状态栏：左侧双圆角，右侧紧贴屏幕边缘
                    rimPath.AddLine(R, yb, L + r, yb);
                    rimPath.AddArc(L + inset, yb - d, d, d, 90.0f, 90.0f);
                    rimPath.AddLine(L + inset, yb - r, L + inset, yt + r);
                    rimPath.AddArc(L + inset, yt, d, d, 180.0f, 90.0f);
                    rimPath.AddLine(L + r, yt, R, yt);
                } else {
                    AppendDockIslandToPath(
                        rimPath,
                        flushLeft  ? L : (L + inset),
                        flushRight ? R : (R - inset),
                        W, cache.dpiScale, yt, yb);
                }
                g.DrawPath(&aaBlendPen, &rimPath);
                g.DrawPath(&borderPen, &rimPath);
            }
        }

        POINT ptDst{ cache.barRect.left, cache.barRect.top };
        SIZE  szDst{ barW, barH };
        POINT ptSrc{ 0, 0 };
        BLENDFUNCTION bf{ AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };

        UpdateLayeredWindow(
            cache.backdropHwnd, hdcScreen,
            &ptDst, &szDst,
            cache.backdropMemDc, &ptSrc,
            0, &bf, ULW_ALPHA);

        if (!IsWindowVisible(cache.backdropHwnd)) {
            SetWindowPos(
                cache.backdropHwnd, HWND_TOPMOST,
                cache.barRect.left, cache.barRect.top, barW, barH,
                SWP_NOACTIVATE | SWP_SHOWWINDOW);
        }

        ReleaseDC(nullptr, hdcScreen);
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
    HINSTANCE m_hInstance = nullptr;
    ULONG_PTR m_gdiplusToken = 0;
    LARGE_INTEGER m_qpcFreq{};
    std::atomic<bool> m_enabled{ true };
    bool m_animTimerRunning = false;
    bool m_highResTimerActive = false;
    bool m_sysAnimEnabled = true;
    UINT m_frameIntervalMs = 16;

    std::atomic<bool> m_isLightTheme{ false };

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

static void LoadConfigFromIni() {
    const std::wstring ini = GetIniPath();
    if (ini.empty() || GetFileAttributesW(ini.c_str()) == INVALID_FILE_ATTRIBUTES) return;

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

// ============================================================================
// 原生 Win11 风格设置界面
// ============================================================================
namespace SettingsUiIds {
    constexpr int CHK_ENABLE      = 3001;
    constexpr int CHK_TASKVIEW    = 3002;
    constexpr int CHK_AUTOSTART   = 3003;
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
    place(SettingsUiIds::CHK_AUTOSTART, 24,  84, 320, 26);

    place(SettingsUiIds::LBL_RADIUS,    24, 128, 224, 24);
    place(SettingsUiIds::EDT_RADIUS,   260, 125,  86, 26);

    place(SettingsUiIds::LBL_PADDING,   24, 164, 224, 24);
    place(SettingsUiIds::EDT_PADDING,  260, 161,  86, 26);

    place(SettingsUiIds::LBL_MARGIN,    24, 200, 224, 24);
    place(SettingsUiIds::EDT_MARGIN,   260, 197,  86, 26);

    place(SettingsUiIds::LBL_SPEED,     24, 236, 224, 24);
    place(SettingsUiIds::EDT_SPEED,    260, 233,  86, 26);

    place(SettingsUiIds::BTN_RESET,     24, 282,  92, 32);
    place(SettingsUiIds::BTN_APPLY,    142, 282, 108, 32);
    place(SettingsUiIds::BTN_CLOSE,    262, 282,  84, 32);
}

static void SyncSettingsControlsFromConfig(HWND hwnd) {
    const bool enabled = TaskbarBeautifier::s_instance && TaskbarBeautifier::s_instance->IsEnabled();
    SendDlgItemMessageW(hwnd, SettingsUiIds::CHK_ENABLE, BM_SETCHECK, enabled ? BST_CHECKED : BST_UNCHECKED, 0);
    SendDlgItemMessageW(hwnd, SettingsUiIds::CHK_TASKVIEW, BM_SETCHECK, g_config.enableTaskViewClick ? BST_CHECKED : BST_UNCHECKED, 0);
    SendDlgItemMessageW(hwnd, SettingsUiIds::CHK_AUTOSTART, BM_SETCHECK, IsAutoStartEnabled() ? BST_CHECKED : BST_UNCHECKED, 0);

    SetDlgItemInt(hwnd, SettingsUiIds::EDT_RADIUS, static_cast<UINT>(std::lround(g_config.dockCornerRadius)), FALSE);
    SetDlgItemInt(hwnd, SettingsUiIds::EDT_PADDING, static_cast<UINT>(std::lround(g_config.islandPaddingLeft)), FALSE);
    SetDlgItemInt(hwnd, SettingsUiIds::EDT_MARGIN, static_cast<UINT>(std::lround(g_config.dockMarginTop)), FALSE);
    SetDlgItemInt(hwnd, SettingsUiIds::EDT_SPEED, static_cast<UINT>(g_config.animSpeedPct), FALSE);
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

    const bool wantAutoStart = (SendDlgItemMessageW(hwnd, SettingsUiIds::CHK_AUTOSTART, BM_GETCHECK, 0, 0) == BST_CHECKED);
    SetAutoStartEnabled(wantAutoStart);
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
        addCtrl(L"BUTTON", L"开机自动启动 BeautyBar", BS_AUTOCHECKBOX | WS_TABSTOP, SettingsUiIds::CHK_AUTOSTART);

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
        return 0;
    }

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
    RECT rc{ 0, 0, ScalePx(374, dpi), ScalePx(334, dpi) };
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
        switch (LOWORD(wParam)) {
        case AppIds::CMD_OPEN_SETTINGS:
            ShowSettingsWindow(g_hInst);
            break;
        case AppIds::CMD_TOGGLE_ENABLE:
            if (TaskbarBeautifier::s_instance) {
                TaskbarBeautifier::s_instance->ToggleEnabled();
            }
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

    g_hInst = hInstance;
    LoadConfigFromIni();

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

    TaskbarBeautifier beautifier;
    TaskbarBeautifier::s_instance = &beautifier;

    if (!beautifier.Initialize(hwnd, hInstance)) {
        DestroyWindow(hwnd);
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
    CloseHandle(hMutex);
    return static_cast<int>(msg.wParam);
}
