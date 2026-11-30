using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Runtime.InteropServices;
using Microsoft.UI.Windowing;
using Microsoft.UI.Composition;
using Microsoft.UI.Composition.SystemBackdrops;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;

internal static class Program
{
    [STAThread]
    private static void Main(string[] args)
    {
        if (args.Length != 2 || !int.TryParse(args[1], out var parentId)) return;
        using var parent = Process.GetProcessById(parentId);
        Native.SetProcessDpiAwarenessContext(new IntPtr(-4));
        WinRT.ComWrappersSupport.InitializeComWrappers();
        Application.Start(_ => { new GlassApplication(args[0], parent); });
    }
}

internal sealed class GlassApplication : Application
{
    private readonly string layout;
    private readonly Process parent;
    private readonly Dictionary<IntPtr, GlassWindow> windows = new();
    private Microsoft.UI.Dispatching.DispatcherQueueTimer timer;
    private string lastLayout = "";
    private DateTime lastWrite = DateTime.MinValue;
    private int pendingHealthChecks;

    internal GlassApplication(string layoutPath, Process owner)
    {
        layout = layoutPath;
        parent = owner;
    }

    protected override void OnLaunched(LaunchActivatedEventArgs args)
    {
        timer = Microsoft.UI.Dispatching.DispatcherQueue.GetForCurrentThread().CreateTimer();
        timer.Interval = TimeSpan.FromMilliseconds(16);
        timer.Tick += (_, _) => Refresh();
        timer.Start();
    }

    private void Refresh()
    {
        if (parent.HasExited) { Exit(); return; }
        string layoutText;
        try
        {
            var writeTime = File.GetLastWriteTimeUtc(layout);
            if (writeTime == lastWrite && (pendingHealthChecks >= 12 || windows.Count == 0)) {
                foreach (var (taskbar, glass) in windows) glass.KeepBehind(taskbar);
                return;
            }
            using var file = new FileStream(layout, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
            using var reader = new StreamReader(file);
            layoutText = reader.ReadToEnd();
            lastWrite = writeTime;
        }
        catch (IOException) { return; }

        if (layoutText != lastLayout)
        {
            var regions = new Dictionary<IntPtr, List<GlassSpan>>();
            foreach (var line in layoutText.Split('\n', StringSplitOptions.RemoveEmptyEntries))
            {
                var tokens = line.Split(' ', StringSplitOptions.RemoveEmptyEntries);
                if (tokens.Length != 7 || !long.TryParse(tokens[0], out var taskbar) ||
                    !int.TryParse(tokens[2], out var x) || !int.TryParse(tokens[3], out var y) ||
                    !int.TryParse(tokens[4], out var width) || !int.TryParse(tokens[5], out var height) ||
                    !int.TryParse(tokens[6], out var radius) || width < 4 || height < 4) continue;
                var parentWindow = new IntPtr(taskbar);
                if (!regions.TryGetValue(parentWindow, out var spans))
                {
                    spans = new List<GlassSpan>();
                    regions.Add(parentWindow, spans);
                }
                spans.Add(new GlassSpan(x, y, width, height, radius));
            }
            foreach (var (taskbar, spans) in regions)
            {
                if (!windows.TryGetValue(taskbar, out var glass))
                {
                    glass = new GlassWindow();
                    windows.Add(taskbar, glass);
                }
                glass.Place(taskbar, spans);
            }
            foreach (var (taskbar, glass) in windows)
            {
                if (!regions.ContainsKey(taskbar)) glass.AppWindow.Hide();
            }
            lastLayout = layoutText;
        }

        if (windows.Count == 0 || ++pendingHealthChecks < 12) return;
        try
        {
            if (!File.Exists(layout + ".ready"))
            {
                foreach (var glass in windows.Values)
                {
                    if (glass.AppWindow.IsVisible && !glass.MicaConnected) return;
                }
                File.WriteAllText(layout + ".ready", "MicaController attached");
            }
        }
        catch (IOException) {}
    }
}

internal readonly record struct GlassSpan(int X, int Y, int Width, int Height, int Radius);

internal sealed class GlassWindow : Window
{
    private readonly IntPtr hwnd;
    private Native.Rect hostBounds;

    internal bool MicaConnected => SystemBackdrop is HighClarityMicaBackdrop mica && mica.Connected;

    internal GlassWindow()
    {
        ExtendsContentIntoTitleBar = true;
        if (AppWindow.Presenter is OverlappedPresenter presenter)
        {
            presenter.SetBorderAndTitleBar(false, false);
            presenter.IsResizable = false;
            presenter.IsMinimizable = false;
            presenter.IsMaximizable = false;
            presenter.IsAlwaysOnTop = true;
        }
        AppWindow.IsShownInSwitchers = false;
        SystemBackdrop = new HighClarityMicaBackdrop();
        Content = new Grid { IsHitTestVisible = false };
        hwnd = WinRT.Interop.WindowNative.GetWindowHandle(this);
        var currentStyle = Native.GetWindowLongPtr(hwnd, -20).ToInt64();
        // Layer alpha blends the actual Windows Mica surface with the desktop.
        Native.SetWindowLongPtr(hwnd, -20, new IntPtr(currentStyle | 0x080800A0));
        uint noBorder = 0xfffffffe, noCorner = 1;
        Native.DwmSetWindowAttribute(hwnd, 34, ref noBorder, sizeof(uint));
        Native.DwmSetWindowAttribute(hwnd, 33, ref noCorner, sizeof(uint));
    }

    internal void KeepBehind(IntPtr taskbar)
    {
        if (!AppWindow.IsVisible || !Native.IsWindowVisible(taskbar)) return;
        // The shell can move the taskbar into a separate composition band.
        // Only reorder if the taskbar is provably beneath this window in our band.
        for (IntPtr sibling = Native.GetWindow(hwnd, 2); sibling != IntPtr.Zero;
             sibling = Native.GetWindow(sibling, 2))
        {
            if (sibling != taskbar) continue;
            Native.SetWindowPos(hwnd, taskbar, 0, 0, 0, 0, 0x0013);
            return;
        }
    }

    internal void Place(IntPtr taskbar, List<GlassSpan> spans)
    {
        if (!Native.GetWindowRect(taskbar, out var bounds)) return;
        var clip = Native.CreateRectRgn(0, 0, 0, 0);
        if (clip == IntPtr.Zero) return;
        foreach (var span in spans)
        {
            int inset = span.Width > 8 && span.Height > 8 ? 2 : 0;
            int x = span.X - bounds.Left, y = span.Y - bounds.Top;
            int diameter = Math.Max(0, (span.Radius - inset) * 2);
            IntPtr part = Native.CreateRoundRectRgn(x + inset, y + inset,
                x + span.Width - inset, y + span.Height - inset, diameter, diameter);
            if (part == IntPtr.Zero) continue;
            Native.CombineRgn(clip, clip, part, 2); // RGN_OR
            Native.DeleteObject(part);
        }

        bool show = !AppWindow.IsVisible;
        // Keep the compositor surface at taskbar size. Animating the region avoids
        // recreating the layered-window backing surface whenever the Dock expands.
        if (show || !bounds.Equals(hostBounds))
        {
            if (!Native.SetWindowPos(hwnd, taskbar, bounds.Left, bounds.Top,
                    bounds.Right - bounds.Left, bounds.Bottom - bounds.Top, 0x0010))
            {
                Native.DeleteObject(clip);
                return;
            }
            hostBounds = bounds;
        }
        if (Native.SetWindowRgn(hwnd, clip, true) == 0)
        {
            Native.DeleteObject(clip);
            return;
        }
        if (show)
        {
            AppWindow.Show(false);
            Native.SetLayeredWindowAttributes(hwnd, 0, 128, 2);
            Native.SetWindowPos(hwnd, taskbar, 0, 0, 0, 0, 0x0013);
        }
    }

}

// The Dock's backdrop windows stay non-activating and behind Explorer.
internal sealed class HighClarityMicaBackdrop : SystemBackdrop
{
    private MicaController controller;
    private SystemBackdropConfiguration configuration;
    internal bool Connected { get; private set; }

    protected override void OnTargetConnected(ICompositionSupportsSystemBackdrop target, XamlRoot root)
    {
        base.OnTargetConnected(target, root);
        if (!MicaController.IsSupported()) return;
        configuration = new SystemBackdropConfiguration
        {
            IsInputActive = true,
            Theme = SystemBackdropTheme.Default
        };
        controller = new MicaController
        {
            Kind = MicaKind.Base,
            TintOpacity = 0.16f,
            LuminosityOpacity = 0.30f,
            TintColor = Windows.UI.Color.FromArgb(255, 40, 40, 40)
        };
        controller.SetSystemBackdropConfiguration(configuration);
        controller.AddSystemBackdropTarget(target);
        Connected = true;
    }

    protected override void OnTargetDisconnected(ICompositionSupportsSystemBackdrop target)
    {
        Connected = false;
        controller?.Dispose();
        controller = null;
        configuration = null;
        base.OnTargetDisconnected(target);
    }
}

internal static class Native
{
    [DllImport("dwmapi.dll")]
    internal static extern int DwmSetWindowAttribute(IntPtr hwnd, int attribute, ref uint value, int size);
    [DllImport("user32.dll")]
    internal static extern bool SetLayeredWindowAttributes(IntPtr hwnd, uint key, byte alpha, uint flags);
    [DllImport("user32.dll")]
    internal static extern bool SetProcessDpiAwarenessContext(IntPtr context);
    [DllImport("user32.dll", EntryPoint = "GetWindowLongPtrW")]
    internal static extern IntPtr GetWindowLongPtr(IntPtr hwnd, int index);
    [DllImport("user32.dll", EntryPoint = "SetWindowLongPtrW")]
    internal static extern IntPtr SetWindowLongPtr(IntPtr hwnd, int index, IntPtr value);
    [StructLayout(LayoutKind.Sequential)]
    internal struct Rect { internal int Left, Top, Right, Bottom; }
    [DllImport("user32.dll")]
    internal static extern bool IsWindowVisible(IntPtr hwnd);
    [DllImport("user32.dll")]
    internal static extern IntPtr GetWindow(IntPtr hwnd, uint command);
    [DllImport("user32.dll")]
    internal static extern bool GetWindowRect(IntPtr hwnd, out Rect rect);
    [DllImport("gdi32.dll")]
    internal static extern IntPtr CreateRectRgn(int left, int top, int right, int bottom);
    [DllImport("gdi32.dll")]
    internal static extern int CombineRgn(IntPtr destination, IntPtr first, IntPtr second, int mode);
    [DllImport("user32.dll")]
    internal static extern int SetWindowRgn(IntPtr hwnd, IntPtr rgn, bool redraw);
    [DllImport("user32.dll")]
    internal static extern bool SetWindowPos(IntPtr hwnd, IntPtr after, int x, int y, int width, int height, uint flags);
    [DllImport("gdi32.dll")]
    internal static extern IntPtr CreateRoundRectRgn(int left, int top, int right, int bottom, int width, int height);
    [DllImport("gdi32.dll")]
    internal static extern bool DeleteObject(IntPtr handle);
}
