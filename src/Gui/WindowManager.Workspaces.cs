using System;
using System.Collections.Generic;
using Zenith.Core.Configuration;
using Zenith.Gui.Graphics;

namespace Zenith.Gui;

internal sealed partial class WindowManager
{
    private DesktopEntry[] _desktops = new DesktopPreferences().Desktops;
    private uint _activeDesktop;
    private readonly List<Window> _recentWindows = new();

    public uint ActiveDesktopId => _activeDesktop;
    public int DesktopCount => _desktops.Length;
    public int ActiveDesktopIndex
    {
        get
        {
            for (int i = 0; i < _desktops.Length; i++) { if (_desktops[i].Id == _activeDesktop) { return i; } }
            return 0;
        }
    }
    public int WorkspaceGeneration { get; private set; }
    /// <summary>The desktop index before the last switch: the slide runs away from it.</summary>
    public int PreviousDesktopIndex { get; private set; }

    public bool IsOnActiveDesktop(Window window) => window.WorkspaceId == _activeDesktop;
    public string DesktopNameAt(int index) => _desktops[index].Name;

    public string DesktopName(uint id)
    {
        foreach (var desktop in _desktops) { if (desktop.Id == id) { return desktop.Name; } }
        return _desktops[0].Name;
    }

    public void InitializeDesktops(DesktopEntry[] desktops)
    {
        _desktops = desktops;
        _activeDesktop = desktops[0].Id;
        WorkspaceGeneration = 0;
        _lowerDirty = true;
    }

    public bool SetDesktops(DesktopEntry[] desktops)
    {
        if (ReferenceEquals(_desktops, desktops)) { return false; }
        _desktops = desktops;
        foreach (Window window in _windows)
        {
            if (!HasDesktop(window.WorkspaceId)) { window.WorkspaceId = desktops[0].Id; }
        }
        if (!HasDesktop(_activeDesktop)) { ChangeWorkspace(desktops[0].Id); }
        else { _lowerDirty = true; RefreshAutoTiles(); }
        return true;
    }

    private bool HasDesktop(uint id)
    {
        foreach (var desktop in _desktops) { if (desktop.Id == id) { return true; } }
        return false;
    }

    public bool SwitchDesktop(int index)
        => index >= 0 && index < _desktops.Length && _desktops[index].Id != _activeDesktop && ChangeWorkspace(_desktops[index].Id);

    public bool StepDesktop(int delta, bool move)
    {
        if (_desktops.Length < 2) { return false; }
        int index = (ActiveDesktopIndex + delta + _desktops.Length) % _desktops.Length;
        Window? window = move ? Focused : null;
        if (move && window is null) { return false; }
        return SwitchToDesktop(index, window);
    }

    private bool SwitchToDesktop(int index, Window? window)
    {
        if (window is not null) { MoveWindow(window, _desktops[index].Id); }
        ChangeWorkspace(_desktops[index].Id);
        if (window is not null) { Focus(window); }
        return true;
    }

    /// <summary>Gives a window to another desktop: it joins the end of the tiles there and leaves fullscreen,
    /// maximized and snapped states behind, since those belong to the space it left.</summary>
    private void MoveWindow(Window window, uint desktop)
    {
        if (window.WorkspaceId == desktop) { return; }
        if (window.IsFullscreen) { ToggleFullscreen(window); }
        if (window.IsMaximized && window.IsTiled) { ToggleMaximize(window); }
        if (_pointerWindow == window) { window.OnPointerLeave(); _pointerWindow = null; }
        if (_contentDrag == window || _dragging == window || _tileDrag == window) { CancelPointerCapture(); }
        window.WorkspaceId = desktop;
        TileLast(window);
        // A window moved away is the most recent there, so it has the focus when that desktop is shown.
        RecordFocus(window);
        Zenith.Core.Log.Write("windows", "moved " + window.Title + " to desktop " + DesktopName(desktop));
    }

    /// <summary>Sends the focused window to the desktop at <paramref name="index"/> and stays here; the rest reflow.</summary>
    public bool SendToDesktop(int index)
    {
        if (index < 0 || index >= _desktops.Length || _desktops[index].Id == _activeDesktop || Focused is not Window window) { return false; }
        Rect from = window.Bounds;
        bool tiled = window.IsTiled && !window.TileHidden;
        MoveWindow(window, _desktops[index].Id);
        window.IsFocused = false;
        if (tiled) { RecordMove(window, from, leaving: true); }
        else if (window == Top) { _transition = new(WindowChange.Closed, window, from); }
        RefreshAutoTiles();
        _lowerDirty = true;
        foreach (Window w in _recentWindows)
        {
            if (!w.IsClosed && !w.IsMinimized && IsOnActiveDesktop(w)) { Focus(w); return true; }
        }
        FocusTopmostVisible();
        return true;
    }

    public void Activate(Window window)
    {
        if (window.IsClosed || !_windows.Contains(window)) { return; }
        if (!IsOnActiveDesktop(window)) { ChangeWorkspace(window.WorkspaceId); }
        Focus(window);
    }

    private bool ChangeWorkspace(uint id)
    {
        if (_pointerWindow is not null) { _pointerWindow.OnPointerLeave(); _pointerWindow = null; }
        if (_contentDrag is not null)
        {
            using var credentials = Zenith.Core.Security.CredentialContext.Enter(_contentDrag.Identity);
            _contentDrag.OnMouseUp(-1, -1);
            _contentDrag = null;
        }
        _dragging = _lastTitleClick = null;
        _snapZone = SnapNone; _snapStart = 0;
        _transition = null;
        CancelPointerFocus();
        foreach (Window window in _windows)
        {
            window.IsFocused = false;
            window.BackdropStamp = -1;
        }
        if (id != _activeDesktop) { WorkspaceGeneration++; PreviousDesktopIndex = ActiveDesktopIndex; }
        _activeDesktop = id;
        // The desktop slides as a whole; its tiles do not animate on their own.
        RefreshAutoTilesQuietly();
        _tileMoves.Clear();
        _lowerDirty = true;
        foreach (Window window in _recentWindows)
        {
            if (!window.IsClosed && !window.IsMinimized && IsOnActiveDesktop(window))
            { Focus(window); return true; }
        }
        FocusTopmostVisible();
        return true;
    }

    private void RecordFocus(Window window)
    {
        if (_recentWindows.Count > 0 && _recentWindows[0] == window) { return; }
        _recentWindows.Remove(window);
        _recentWindows.Insert(0, window);
    }

    public void SwitcherCandidates(List<Window> result, DesktopPreferences preferences)
    {
        result.Clear();
        IReadOnlyList<Window> order = preferences.SwitcherSort == 1 ? _opened : _recentWindows;
        foreach (Window window in order)
        {
            if (!window.IsClosed && (preferences.SwitcherScope == 1 || IsOnActiveDesktop(window))) { result.Add(window); }
        }
        if (preferences.SwitcherSort == 2)
        { result.Sort((a, b) => string.Compare(a.Title, b.Title, StringComparison.OrdinalIgnoreCase)); }
        if (preferences.SwitcherGroup == 0) { return; }
        // Pick the most recently used live window of each application, independently of the displayed order.
        var groups = new Dictionary<string, Window>(StringComparer.OrdinalIgnoreCase);
        foreach (Window window in _recentWindows)
        {
            if (result.Contains(window)) { groups.TryAdd(window.AppId, window); }
        }
        result.RemoveAll(w => groups.TryGetValue(w.AppId, out var winner) && winner != w);
    }
}
