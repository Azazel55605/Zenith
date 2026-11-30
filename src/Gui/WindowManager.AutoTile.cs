using System;
using System.Collections.Generic;
using Zenith.Core.Configuration;
using Zenith.Gui.Graphics;

namespace Zenith.Gui;

/// <summary>A tile that moved in the last reflow: the desktop animates it from <see cref="From"/> to its bounds.
/// An empty <see cref="From"/> means the tile appeared; <see cref="Leaving"/> means it left this desktop.</summary>
internal readonly record struct TileMove(Window Window, Rect From, bool Leaving = false);

internal sealed partial class WindowManager
{
    private readonly List<Window> _tileOrder = new();
    private readonly List<Window> _tileWindows = new();
    private readonly List<AutoTileLayout.Limits> _tileLimits = new();
    private readonly List<Rect> _tileSlots = new();
    private readonly List<int> _tilePriority = new();
    private int _tileInnerGap, _tileOuterGap;
    public bool AutoTile { get; }
    public bool HasTiledWindows => AutoTile && _tileWindows.Count > 0;
    public int TileSplit { get; private set; } = DesktopPreferences.DefaultTileSplit;

    /// <summary>Per desktop: the layout picked with the keyboard (null follows the saved default) and the BSP tree.</summary>
    private sealed class DesktopTiles
    {
        public TileLayout? Layout;
        public readonly TileTree<Window> Tree = new();
    }
    private readonly Dictionary<uint, DesktopTiles> _desktopTiles = new();
    public TileLayout DefaultTileLayout { get; private set; }
    private DesktopTiles ActiveTiles
    {
        get
        {
            if (!_desktopTiles.TryGetValue(_activeDesktop, out DesktopTiles? tiles)) { tiles = new(); _desktopTiles[_activeDesktop] = tiles; }
            return tiles;
        }
    }
    public TileLayout ActiveTileLayout => ActiveTiles.Layout ?? DefaultTileLayout;

    // Reflow motion: where each tile was before the layout changed, until the desktop takes it.
    private readonly List<TileMove> _tileMoves = new();
    private bool _recordTileMoves = true;
    /// <summary>Changes when a layout changes by the keyboard, for the desktop's short notice.</summary>
    public int TileLayoutGeneration { get; private set; }

    public bool SetTileLayout(int percent, int innerGap, int outerGap)
    {
        if (!AutoTile) { return false; }
        int next = Math.Clamp(percent, DesktopPreferences.MinimumTileSplit, DesktopPreferences.MaximumTileSplit);
        if (TileSplit == next && _tileInnerGap == innerGap && _tileOuterGap == outerGap) { return false; }
        TileSplit = next;
        _tileInnerGap = innerGap;
        _tileOuterGap = outerGap;
        RefreshAutoTiles();
        return true;
    }

    /// <summary>The saved layout for desktops whose layout was not picked with the keyboard.</summary>
    public bool SetDefaultTileLayout(TileLayout layout)
    {
        if (!AutoTile || layout == DefaultTileLayout) { return false; }
        DefaultTileLayout = layout;
        RefreshAutoTiles();
        return true;
    }

    /// <summary>Selects the next or previous layout for the active desktop.</summary>
    public bool StepTileLayout(int delta)
    {
        if (!AutoTile || delta == 0) { return false; }
        int next = ((int)ActiveTileLayout + Math.Sign(delta) + TileLayouts.Count) % TileLayouts.Count;
        ActiveTiles.Layout = (TileLayout)next;
        TileLayoutGeneration++;
        RefreshAutoTiles();
        Zenith.Core.Log.Write("windows", "tile layout " + TileLayouts.Names[next] + " desktop=" + _activeDesktop);
        return true;
    }

    /// <summary>Grows the focused tile: the master share in Master and Dwindle, the focused split in BSP.</summary>
    public bool AdjustTileSplit(int delta)
    {
        if (!AutoTile) { return false; }
        if (ActiveTileLayout == TileLayout.Bsp)
        {
            if (Focused is not Window w || !w.IsTiled || !ActiveTiles.Tree.Adjust(w, delta)) { return false; }
            RefreshAutoTiles();
            return true;
        }
        return SetTileLayout(TileSplit + delta, _tileInnerGap, _tileOuterGap);
    }

    public bool HasTileMoves => _tileMoves.Count > 0;

    /// <summary>Takes the tiles that moved since the last call, oldest position first.</summary>
    public void TakeTileMoves(List<TileMove> result)
    {
        result.Clear();
        result.AddRange(_tileMoves);
        _tileMoves.Clear();
    }

    /// <summary>Leaves the given windows out of the scene while the desktop composes the base of an animation.</summary>
    public void HideForMotion(List<TileMove> moves, bool hidden)
    {
        foreach (TileMove move in moves) { move.Window.MotionHidden = hidden; }
        _lowerDirty = true;
    }

    private void RecordMove(Window w, Rect from, bool leaving = false)
    {
        if (!_recordTileMoves) { return; }
        for (int i = 0; i < _tileMoves.Count; i++)
        {
            if (_tileMoves[i].Window != w) { continue; }
            _tileMoves[i] = _tileMoves[i] with { Leaving = leaving };
            return;
        }
        _tileMoves.Add(new(w, from, leaving));
    }

    private bool CanTile(Window window)
    {
        var minimum = window.MinimumSize;
        return window.CanResize && !window.FloatingByChoice && !window.IsMinimized && !window.IsClosed
            && minimum.Width <= _workArea.W && minimum.Height <= _workArea.H;
    }

    private bool Visible(Window w) => IsOnActiveDesktop(w) && !w.IsMinimized && !w.TileHidden && !w.MotionHidden;

    /// <summary>Tiles shown now: the focus ring appears only when there is another tile to tell it from.</summary>
    private int _visibleTiles;

    public void RefreshAutoTiles()
    {
        if (!AutoTile) { return; }
        _tileWindows.Clear();
        _tileLimits.Clear();
        int selected = -1;
        Window? focused = null;
        foreach (Window w in _tileOrder)
        {
            if (!IsOnActiveDesktop(w)) { continue; }
            bool wasShown = w.IsTiled && !w.TileHidden && !w.IsMinimized;
            Rect was = w.Bounds;
            w.TileHidden = false;
            bool wasTiled = w.IsTiled;
            w.IsTiled = CanTile(w);
            if (!w.IsTiled)
            {
                if (wasTiled && !w.FloatingByChoice && !w.IsClosed && !w.IsMinimized && w.FloatingBounds is Rect previous)
                {
                    // A smaller display or a decoration change can make this client's minimum impossible.
                    // Restore its independent rectangle and keep the title reachable.
                    Rect rect = FloatingRect(w, previous);
                    if (w.IsMaximized) { w.RestoreBounds = rect; }
                    else if (w.IsFullscreen) { w.WindowedBounds = rect; }
                    else { w.SetBounds(rect); }
                    w.FloatingBounds = null;
                }
                continue;
            }
            w.FloatingBounds ??= w.Bounds;
            if (w.IsFocused) { selected = _tileWindows.Count; focused = w; }
            _tileWindows.Add(w);
            _wasShown.Add(wasShown); _wasBounds.Add(was);
            var min = w.MinimumSize;
            var max = w.MaximumSize;
            _tileLimits.Add(new(min.Width, min.Height, max.Width, max.Height));
        }

        int lastStack = 0;
        _tilePriority.Clear();
        foreach (Window w in _recentWindows)
        {
            int index = _tileWindows.IndexOf(w);
            if (index < 0) { continue; }
            _tilePriority.Add(index);
            if (selected < 0) { selected = index; }
            if (lastStack == 0 && index > 0) { lastStack = index; }
        }
        DesktopTiles tiles = ActiveTiles;
        tiles.Tree.Sync(_tileWindows, focused);
        TileLayout layout = ActiveTileLayout;
        if (layout == TileLayout.Master)
        { AutoTileLayout.Arrange(_workArea, _tileLimits, TileSplit, _tileInnerGap, _tileOuterGap, selected, lastStack, _tileSlots); }
        else
        { TileLayouts.Arrange(layout, _workArea, _tileLimits, _tileWindows, TileSplit, _tileInnerGap, _tileOuterGap, selected, _tilePriority, tiles.Tree, _tileSlots); }
        _visibleTiles = 0;
        for (int i = 0; i < _tileWindows.Count; i++)
        {
            Window w = _tileWindows[i];
            Rect slot = _tileSlots[i];
            w.TileHidden = slot.IsEmpty;
            if (w.TileHidden) { continue; }
            _visibleTiles++;
            if (w.IsMaximized) { w.RestoreBounds = slot; }
            else if (w.IsFullscreen) { w.WindowedBounds = slot; }
            else if (!SameRect(w.Bounds, slot))
            {
                RecordMove(w, _wasShown[i] ? _wasBounds[i] : default);
                w.SetBounds(slot);
            }
            else if (!_wasShown[i]) { RecordMove(w, default); }
        }
        _wasShown.Clear(); _wasBounds.Clear();
        _lowerDirty = true;
    }
    private readonly List<bool> _wasShown = new();
    private readonly List<Rect> _wasBounds = new();

    /// <summary>Reflows without reporting motion: the desktop animates the whole change some other way.</summary>
    private void RefreshAutoTilesQuietly()
    {
        bool record = _recordTileMoves;
        _recordTileMoves = false;
        RefreshAutoTiles();
        _recordTileMoves = record;
    }

    public bool StepTile(int delta)
    {
        if (!AutoTile || _tileWindows.Count == 0 || delta == 0) { return false; }
        int index = Focused is Window w ? _tileWindows.IndexOf(w) : -1;
        int next = index < 0 ? (delta < 0 ? _tileWindows.Count - 1 : 0)
            : (index + Math.Sign(delta) + _tileWindows.Count) % _tileWindows.Count;
        return SelectTile(index, next, false);
    }

    public bool DirectionalTile(int dx, int dy, bool swap)
    {
        if (!AutoTile || _tileWindows.Count == 0) { return false; }
        int index = Focused is Window w ? _tileWindows.IndexOf(w) : -1;
        if (index < 0) { return !swap && SelectTile(-1, 0, false); }
        return SelectTile(index, AutoTileLayout.Neighbor(_tileSlots, index, dx, dy), swap);
    }

    private bool SelectTile(int index, int next, bool swap)
    {
        if (next < 0 || index == next) { return false; }
        if (!swap) { Focus(_tileWindows[next]); return true; }
        SwapTiles(_tileWindows[index], _tileWindows[next]);
        return true;
    }

    private void SwapTiles(Window a, Window b)
    {
        int first = _tileOrder.IndexOf(a), second = _tileOrder.IndexOf(b);
        if (first < 0 || second < 0) { return; }
        (_tileOrder[first], _tileOrder[second]) = (_tileOrder[second], _tileOrder[first]);
        ActiveTiles.Tree.Swap(a, b);
        RefreshAutoTiles();
    }

    /// <summary>Puts a window that changed desktop last in the tile order, so it joins the stack there.</summary>
    private void TileLast(Window window)
    {
        if (!AutoTile || !_tileOrder.Remove(window)) { return; }
        _tileOrder.Add(window);
    }

    private Rect FloatingRect(Window w, Rect previous)
    {
        var min = w.MinimumSize;
        return KeepBoundsIn(new(previous.X, previous.Y,
            Math.Max(min.Width, Math.Min(previous.W, _workArea.W)),
            Math.Max(min.Height, Math.Min(previous.H, _workArea.H))), _workArea);
    }

    public bool ToggleFloating()
    {
        if (!AutoTile || Focused is not Window window || !window.CanResize) { return false; }
        if (window.IsFullscreen) { ToggleFullscreen(window); }
        if (window.IsMaximized) { ToggleMaximize(window); }
        if (window.IsTiled && window.FloatingBounds is Rect previous)
        {
            window.SetBounds(FloatingRect(window, previous));
        }
        window.FloatingByChoice = !window.FloatingByChoice;
        window.FloatingBounds = null;
        window.SnapRestore = null;
        RefreshAutoTiles();
        Focus(window);
        return true;
    }

    private void RaiseWindow(Window w)
    {
        // A tiled application's ordinary focus change keeps floating tools above its tile.
        if (AutoTile && w.IsTiled && !w.IsFullscreen && !w.IsMaximized)
        {
            _windows.Remove(w);
            int floating = _windows.FindIndex(other => IsOnActiveDesktop(other) && !other.IsTiled && !other.IsMinimized);
            _windows.Insert(floating < 0 ? _windows.Count : floating, w);
        }
        else if (w != _windows[^1])
        {
            _windows.Remove(w);
            _windows.Add(w);
        }
    }

    // ---------- Dragging a tile by its title onto another tile swaps the two.
    private Window? _tileDrag, _tileDrop;
    private int _tileDragX, _tileDragY;

    private void StartTileDrag(Window w, int x, int y) { _tileDrag = w; _tileDrop = null; _tileDragX = x; _tileDragY = y; }

    /// <summary>The tile a title drag would swap with, or null.</summary>
    public Rect? TileDropTarget => _tileDrag is not null && _tileDrop is not null ? _tileDrop.Bounds : null;

    private void ContinueTileDrag(Input input)
    {
        Window dragged = _tileDrag!;
        if (input.Left)
        {
            if (Math.Abs(input.X - _tileDragX) <= 8 && Math.Abs(input.Y - _tileDragY) <= 8 && _tileDrop is null) { return; }
            _lastTitleClick = null;
            Window? over = null;
            foreach (Window w in _tileWindows)
            {
                if (w != dragged && Visible(w) && w.Bounds.Contains(input.X, input.Y)) { over = w; break; }
            }
            if (over != _tileDrop) { _tileDrop = over; _lowerDirty = true; }
            return;
        }
        Window? target = _tileDrop;
        _tileDrag = _tileDrop = null;
        _lowerDirty = true;
        if (target is null || dragged.IsClosed || !dragged.IsTiled || !target.IsTiled) { return; }
        SwapTiles(dragged, target);
        Focus(dragged);
        Zenith.Core.Log.Write("windows", "tile drag swapped " + dragged.Title + " with " + target.Title);
    }
}
