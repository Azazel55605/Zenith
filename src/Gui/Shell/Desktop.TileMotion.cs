using System.Collections.Generic;
using Cosmos.Kernel.System.Diagnostics;
using Zenith.Core.Configuration;
using Zenith.Gui.Graphics;
using Zenith.Gui.Motion;

namespace Zenith.Gui.Shell;

/// <summary>
/// Tiling motion: when a reflow moves tiles (a window opens, closes, swaps, changes layout or desktop), every tile
/// slides from where it was to its new place at once. Switching desktops slides the work area sideways.
/// </summary>
internal sealed partial class Desktop
{
    private const long TileMicros = 200_000, SlideMicros = 220_000;
    private readonly List<TileMove> _tileMoves = new();
    private readonly List<PixelLayer> _tileLayers = new();
    private readonly PixelLayer _slideLayer = new();

    private PixelLayer TileLayer(int index)
    {
        while (_tileLayers.Count <= index) { _tileLayers.Add(new PixelLayer()); }
        return _tileLayers[index];
    }

    private void DropTileMoves() { Windows.TakeTileMoves(_tileMoves); _tileMoves.Clear(); }

    private static long Pages(Rect r) => (long)r.W * r.H * sizeof(int) / 4096 + 1;

    /// <summary>Starts the reflow animation; false when there is nothing to animate (the caller goes on as before).</summary>
    private bool StartTileMotion(WindowTransition? change, int percent)
    {
        Windows.TakeTileMoves(_tileMoves);
        if (_tileMoves.Count == 0) { return false; }
        Rect screen = _scene.Bounds;
        // A window that closed is gone from the reflow; it fades out with the rest moving in around it.
        if (change is WindowTransition { Change: WindowChange.Closed or WindowChange.Minimized } gone)
        { _tileMoves.Add(new TileMove(gone.Window, gone.From, Leaving: true)); }

        long pages = 0;
        foreach (TileMove move in _tileMoves) { pages += Pages((move.From.IsEmpty ? move.Window.Bounds : move.From).Intersect(screen)); }
        if (percent == 0 || _tileMoves.Count > 24 || !MotionMemory() || (ulong)pages + MotionReservePages > MemoryInfo.FreePages)
        { _tileMoves.Clear(); return false; }

        // What each tile looked like where it was: the scene still holds the last frame.
        for (int i = 0; i < _tileMoves.Count; i++)
        {
            Rect from = _tileMoves[i].From.Intersect(screen);
            if (!from.IsEmpty) { TileLayer(i).Capture(_scene.Pixels, _scene.Width, _scene.Height, from); }
        }

        // The base is the desktop without the moving tiles.
        Windows.HideForMotion(_tileMoves, true);
        _lowerValid = false; _composeAll = true;
        ComposeScene();
        CopyBase();
        Windows.HideForMotion(_tileMoves, false);
        _lowerValid = false; _composeAll = true;

        // The finished scene: new tiles fade in from what they show at their place, and a reflow that interrupts
        // this one starts from it (motion frames draw elsewhere and leave the scene alone).
        ComposeScene(); _composeAll = true;

        bool first = true;
        for (int i = 0; i < _tileMoves.Count; i++)
        {
            TileMove move = _tileMoves[i];
            Rect from, to; int fromAlpha = 255, toAlpha = 255;
            if (move.Leaving)
            {
                from = move.From.Intersect(screen);
                if (from.IsEmpty) { continue; }
                to = Shrunk(from); toAlpha = 0;
            }
            else if (move.From.IsEmpty)
            {
                to = move.Window.Bounds.Intersect(screen);
                if (to.IsEmpty) { continue; }
                TileLayer(i).Capture(_scene.Pixels, _scene.Width, _scene.Height, to);
                from = Shrunk(to); fromAlpha = 0;
            }
            else
            {
                from = move.From.Intersect(screen); to = move.Window.Bounds.Intersect(screen);
                if (from.IsEmpty || to.IsEmpty) { continue; }
            }
            if (first) { _motion.Begin(_motionBase!, TileLayer(i), from, to, fromAlpha, toAlpha, Micros(FrameStats.Now), TileMicros * percent / 100); first = false; }
            else { _motion.AddLayer(TileLayer(i), from, to, fromAlpha, toAlpha); }
        }
        int count = _tileMoves.Count;
        _tileMoves.Clear();
        if (first) { return false; }
        _sceneDirty = true;
        _motionName = "Tiles count=" + count;
        return true;
    }

    /// <summary>Pushes the old desktop's work area out and the new one in from the side of the desktop chosen;
    /// the panel stays. False when there is not enough memory (the caller cross-fades instead).</summary>
    private bool StartWorkspaceSlide(int percent)
    {
        Rect work = Windows.WorkArea, band = new(0, work.Y, _scene.Width, work.H);
        band = band.Intersect(_scene.Bounds);
        if (band.IsEmpty || (ulong)(2 * Pages(band)) + MotionReservePages > MemoryInfo.FreePages) { return false; }
        int direction = Windows.ActiveDesktopIndex >= Windows.PreviousDesktopIndex ? 1 : -1;
        _motionLayer.Capture(_scene.Pixels, _scene.Width, _scene.Height, band);
        var (shown, docked) = WantedBar();
        SetBar(shown, docked);
        ComposeScene();
        CopyBase();
        _slideLayer.Capture(_scene.Pixels, _scene.Width, _scene.Height, band);
        int width = _scene.Width;
        _motion.Begin(_motionBase!, _motionLayer, band, band.Offset(-direction * width, 0), 255, 255, Micros(FrameStats.Now), SlideMicros * percent / 100);
        _motion.AddLayer(_slideLayer, band.Offset(direction * width, 0), band, 255, 255);
        _motionName = "Workspace slide";
        return true;
    }

    // ---------- A short notice naming the layout picked with the keyboard.
    private int _layoutGeneration;
    private long _layoutNoticeUntil;
    private const long LayoutNoticeMicros = 900_000;
    private bool LayoutNoticeShown => _layoutNoticeUntil != 0;

    private void UpdateLayoutNotice()
    {
        long now = Micros(FrameStats.Now);
        if (Windows.TileLayoutGeneration != _layoutGeneration)
        {
            _layoutGeneration = Windows.TileLayoutGeneration;
            _layoutNoticeUntil = now + LayoutNoticeMicros;
            _sceneDirty = _composeAll = true;
        }
        else if (_layoutNoticeUntil != 0 && now >= _layoutNoticeUntil)
        {
            _layoutNoticeUntil = 0;
            _sceneDirty = _composeAll = true;
        }
    }

    private void DrawLayoutNotice()
    {
        if (!LayoutNoticeShown) { return; }
        string text = TileLayouts.Titles[(int)Windows.ActiveTileLayout];
        int width = Fonts.Regular.MeasureString(text, 15) + 48, height = 44;
        Rect work = Windows.WorkArea;
        Rect pill = new(work.X + (work.W - width) / 2, work.Y + (work.H - height) / 2, width, height);
        _scene.FillRoundRect(pill, height / 2, Theme.Raised);
        _scene.StrokeRoundRect(pill, height / 2, Theme.WindowBorder);
        _scene.DrawTextCentered(text, Fonts.Regular, 15, Theme.TextPrimary, pill, true);
    }
}
