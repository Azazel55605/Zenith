using System;
using System.Collections.Generic;
using Cosmos.Kernel.System.Keyboard;
using Zenith.Core.Processes;
using Zenith.Core.Security;
using Zenith.Gui.Graphics;

namespace Zenith.Gui;

// Process workers only touch owned buffers/queues. WindowManager is mutated
// exclusively by the desktop tick. A host is permanently bound to one login.
internal sealed class NativeClientHost : IProcessGraphicsHost, IProcessTerminalHost
{
    private readonly List<Zenith.Gui.Terminal.ClientTerminal> _terminals = new();
    /// <summary>Whether a client's terminal session has a command or background job a logout would interrupt.</summary>
    public bool TerminalBusy(Zenith.Core.Shell.Shell? requester)
    {
        lock (_gate) { foreach (var t in _terminals) { if (!t.Closed && t.BlocksLogout(requester)) { return true; } } }
        return false;
    }
    /// <summary>The programs whose terminal sessions are busy, for Sunset's list of what is in the way.</summary>
    public HashSet<int> BusyTerminalOwners()
    {
        var owners = new HashSet<int>();
        lock (_gate) { foreach (var t in _terminals) { if (!t.Closed && t.Busy) { owners.Add(t.OwnerPid); } } }
        return owners;
    }
    public IProcessTerminal? OpenTerminal(int columns, int ownerPid)
    {
        lock (_gate)
        {
            if (_stopped || Accounts.Generation != _generation || _terminals.Count >= 16) { return null; }
            var terminal = new Zenith.Gui.Terminal.ClientTerminal(_identity, columns, ownerPid, (name, argument) => Zenith.Apps.TerminalWindow.OpenApp?.Invoke(name, argument) ?? false);
            _terminals.Add(terminal); return terminal;
        }
    }
    private readonly object _gate = new();
    // A window opens with the client's first frame, or empty if that takes too long.
    private const long FirstFrameMilliseconds = 500;
    // A window the desktop opens larger (the "fit" windows setting) waits for a frame at that size, so the
    // compact first frame is never shown; a slow program (TCG) gets this long before it opens anyway.
    private const long FittedFrameMilliseconds = 1500;
    private readonly List<(ProcessSurface Surface, long Since, bool Fitted)> _pending = new();
    private readonly List<ProcessSurface> _surfaces = new();
    private readonly Credentials _identity;
    private readonly int _generation;
    private bool _stopped;
    public NativeClientHost(Credentials identity) { _identity = identity; _generation = Accounts.Generation; }
    public IProcessGraphicsHost? ForUser(uint uid) => uid == _identity.Uid ? this : null;
    /// <summary>Tells every program to read its appearance again (a new widget or button style).</summary>
    public void ResetAll()
    {
        lock (_gate) { foreach (var surface in _surfaces) { if (!surface.Ended) { surface.Send(new(7, 0, 0, 0, 0, 0)); } } }
    }
    /// <summary>Tells program <paramref name="pid"/> that button <paramref name="index"/> of its notification
    /// <paramref name="id"/> was pressed (event 13: code = button, extra = notification). False when it has no window.</summary>
    public bool SendNotificationAction(int pid, int index, int id)
    {
        lock (_gate)
        {
            foreach (var surface in _surfaces) { if (!surface.Ended && surface.OwnerPid == pid) { surface.Send(new(13, index, 0, 0, 0, id)); return true; } }
            return false;
        }
    }
    public ProcessSurface? Open(int width, int height, string title, int format = 1)
    {
        lock (_gate)
        {
            _surfaces.RemoveAll(s => s.Ended);
            _pending.RemoveAll(p => p.Surface.Ended);
            if (_stopped || Accounts.Generation != _generation || _surfaces.Count >= 4) { return null; }
            var surface = new ProcessSurface(width, height, title, format);
            _surfaces.Add(surface); _pending.Add((surface, System.Diagnostics.Stopwatch.GetTimestamp(), false)); return surface;
        }
    }
    public void Tick(WindowManager windows)
    {
        lock (_gate)
        {
            if (_stopped) { return; }
            if (Accounts.Generation != _generation) { StopCore(); return; }
            for (int i = _terminals.Count - 1; i >= 0; i--)
            {
                _terminals[i].Tick();
                if (_terminals[i].Closed) { _terminals.RemoveAt(i); }
            }
            long now = System.Diagnostics.Stopwatch.GetTimestamp();
            for (int i = 0; i < _pending.Count; i++)
            {
                var (surface, since, fitted) = _pending[i];
                if (surface.OwnerPid == 0 && !surface.Ended) { continue; }
                long waited = (now - since) * 1000 / System.Diagnostics.Stopwatch.Frequency;
                if (!windows.AutoTile && !fitted && !surface.Ended && surface.Resizable && FitToScreen(surface, windows.WorkArea))
                { _pending[i] = (surface, now, true); continue; }
                if (!surface.Ended && (fitted ? !surface.PresentedAtRequestedSize && waited < FittedFrameMilliseconds
                    : !surface.HasPresented && waited < FirstFrameMilliseconds)) { continue; }
                _pending.RemoveAt(i--);
                if (!surface.Ended)
                {
                    var window = new ClientWindow(surface, _identity);
                    if (surface.AppId is string appId) { window.AppId = appId; }
                    windows.Open(window, surface.WorkspaceId);
                    // Where its content starts on screen: gates turn content coordinates into pointer moves.
                    Zenith.Core.Log.Write("graphics", "native surface opened " + surface.Width + "x" + surface.Height + " at " + window.Content.X + "," + window.Content.Y);
                }
            }
            _surfaces.RemoveAll(s => s.Ended);
        }
    }
    /// <summary>With the "fit" windows setting, asks a resizable program that has not been shown yet for a
    /// size that suits the screen. False when it keeps its own size.</summary>
    private static bool FitToScreen(ProcessSurface surface, Rect work)
    {
        if (Zenith.Core.Configuration.SystemConfiguration.Settings.Current.Windows != 0) { return false; }
        var size = surface.FrameSize;
        int maximumWidth = surface.DynamicFramebuffer ? ProcessSurface.MaximumWidth : 1920, maximumHeight = surface.DynamicFramebuffer ? ProcessSurface.MaximumHeight : 1200;
        if (WindowOpening.Fit(size.Width, size.Height, work.W, work.H - Window.TitleBarHeight, maximumWidth, maximumHeight) is not { } fit) { return false; }
        surface.RequestResize(fit.Width, fit.Height);
        Zenith.Core.Log.Write("graphics", "native surface fitted " + size.Width + "x" + size.Height + " to " + fit.Width + "x" + fit.Height);
        return true;
    }
    private void StopCore()
    { _stopped = true; foreach (var t in _terminals) { t.Close(); t.Tick(); } _terminals.Clear(); foreach (var s in _surfaces) { s.Dispose(); } _surfaces.Clear(); _pending.Clear(); }
    public void Stop() { lock (_gate) { StopCore(); } }

    private sealed class ClientWindow : Window
    {
        private readonly ProcessSurface _surface;
        private int[] _frame;
        private int _frameWidth, _frameHeight;
        private bool _wasResizable;
        private readonly ProcessMaterialRegion[] _materials = new ProcessMaterialRegion[ProcessMaterialRegion.MaximumRegions];
        private readonly MaterialCache? _composition;
        private readonly ProcessMaterialRegion[] _effective = new ProcessMaterialRegion[ProcessMaterialRegion.MaximumRegions];
        private int _materialCount;
        // A client's page change: the old frame fades into the live one. Buffers stay for the window's life.
        private const long FadeMicros = 150_000;
        private const ulong FadeReservePages = 4096;
        private int[]? _fadeFrom, _fadeMix;
        private (int X, int Y, int Width, int Height, int Rise) _fade;
        private bool _fading;
        private long _fadeStart, _fadeDuration;
        private int _fadeFrames;
        private static long Micros => System.Diagnostics.Stopwatch.GetTimestamp() / Math.Max(1, System.Diagnostics.Stopwatch.Frequency / 1_000_000);
        private void BeginFade((int X, int Y, int Width, int Height, int Rise) fade)
        {
            int percent = Zenith.Core.Configuration.SystemConfiguration.Settings.AnimationPercent;
            if (percent == 0) { return; }
            if (_fadeFrom?.Length != _frame.Length)
            {
                if (Cosmos.Kernel.System.Diagnostics.MemoryInfo.FreePages < (ulong)(_frame.Length * sizeof(int) * 2 / 4096) + FadeReservePages) { return; }
                _fadeFrom = new int[_frame.Length]; _fadeMix = new int[_frame.Length];
            }
            Array.Copy(_frame, _fadeFrom, _frame.Length);
            _fade = fade; _fadeDuration = FadeMicros * percent / 100; _fadeStart = Micros; _fadeFrames = 0; _fading = true;
        }
        private void AdvanceFade()
        {
            long elapsed = Micros - _fadeStart;
            if (elapsed >= _fadeDuration) { EndFade("Finished"); return; }
            int shown = Zenith.Gui.Motion.MotionCurve.EaseOut(Zenith.Gui.Motion.MotionCurve.Linear(elapsed, _fadeDuration)) * 256 / Zenith.Gui.Motion.MotionCurve.One;
            Array.Copy(_frame, _fadeMix!, _frame.Length);
            Zenith.Gui.Motion.PixelBlend.MixRegion(_fadeFrom!, _frame, _fadeMix!, _frameWidth, _fade.X, _fade.Y, _fade.Width, _fade.Height, _fade.Rise * (256 - shown) / 256, shown);
            _fadeFrames++;
        }
        private void EndFade(string ended)
        {
            if (!_fading) { return; }
            _fading = false;
            Zenith.Core.Log.Write("motion", "ClientFade frames=" + _fadeFrames + " elapsed=" + (Micros - _fadeStart) + " ended=" + ended);
        }
        public ClientWindow(ProcessSurface surface, Credentials identity) : base(surface.Title, surface.Width, surface.Height + TitleBarHeight)
        { _surface = surface; Identity = identity; _frameWidth = surface.Width; _frameHeight = surface.Height; _frame = new int[surface.Width * surface.Height]; if (surface.Format == 2) { _composition = new(ProcessSurface.MaximumPixels); } }
        public override int OwnerPid => _surface.OwnerPid;
        public override bool UnifiedChrome => _surface.Resizable;
        public override bool CanResize => _surface.Resizable;
        public override (int Width, int Height) MinimumSize { get { var minimum = _surface.Minimum; return (minimum.Width, minimum.Height + TitleBarHeight); } }
        public override (int Width, int Height) MaximumSize => _surface.DynamicFramebuffer
            ? (ProcessSurface.MaximumWidth, ProcessSurface.MaximumHeight + TitleBarHeight) : (1920, 1200 + TitleBarHeight);
        protected override void OnResized() => _surface.RequestResize(Content.W, Content.H);
        public override bool UpdateWhenMinimized => true;
        public override bool HasUnsavedChanges => _surface.Unsaved;
        public override void Close() { if (_surface.RequestClose()) { _composition?.Dispose();base.Close(); } }
        public override void EndSession() { _composition?.Dispose();_surface.Dispose(); base.Close(); }
        public override bool Update()
        {
            if (_surface.TakeResizeRefusal())
            {
                if (IsTiled) { FloatingByChoice = true; FloatingBounds = null; }
                IsMaximized = IsFullscreen = false;
                var accepted = _surface.FrameSize;
                SetBounds(new Rect(Bounds.X, Bounds.Y, accepted.Width, accepted.Height + TitleBarHeight));
                return true;
            }
            if (_surface.Ended) { _composition?.Dispose();base.Close(); Zenith.Core.Log.Write("graphics", "native surface retired"); return true; }
            bool changed = _wasResizable != _surface.Resizable; _wasResizable = _surface.Resizable;
            string title = _surface.Title;
            if (title != Title) { Title = title; changed = true; }
            var size = _surface.FrameSize;
            if (size.Width != _frameWidth || size.Height != _frameHeight)
            {
                _frame = new int[size.Width * size.Height]; EndFade("Resized"); Array.Fill(_frame, (int)(Theme.WindowBackground | 0xff000000U)); _frameWidth = size.Width; _frameHeight = size.Height; _materialCount = 0; changed = true;
                // The program took the desktop's opening size after its window was already shown (it was slow):
                // the window follows. Resizes the person makes already have this size.
                if (!IsTiled && !IsMaximized && !IsFullscreen && (Content.W != size.Width || Content.H != size.Height))
                { SetBounds(new Rect(Bounds.X, Bounds.Y, size.Width, size.Height + TitleBarHeight)); }
            }
            UpdateDamage = null;
            if (IsMinimized || TileHidden) { EndFade("Hidden"); return changed; }
            if (_surface.TakeFade() is { } fade) { BeginFade(fade); }
            bool copied = _surface.CopyFrame(_frame, false, _materials, out int count, out int left, out int top, out int right, out int bottom);
            if (copied) { _materialCount = count; }
            if (!_fading)
            {
                if (changed || !copied) { return copied || changed; }
                if (right <= left || bottom <= top) { return false; }   // the same frame again
                UpdateDamage = new Rect(left, top, right - left, bottom - top);
                return true;
            }
            AdvanceFade();
            return true;
        }
        public override void CaptureBackdrop(Surface surface, Rect content)
        {
            if (_composition is null || content.W != _frameWidth || content.H != _frameHeight) { BackdropStamp = -1; return; }
            int area = 0; bool blur = false, any = false;
            int scale = _surface.Resizable ? MaterialPolicy.SampleScale(_frameWidth, _frameHeight, (MaterialResources.Policy.Effective & 2) != 0, wideCounts: false) : 1;
            for (int i = 0; i < _materialCount; i++)
            {
                var r = _materials[i]; uint tint = r.Role is 1 or 3 ? Theme.Panel : Theme.Raised;
                int effect = r.Role == 1 && (MaterialResources.Policy.Effective & 4) == 0 ? 0
                    : MaterialResources.Policy.Effect(r.Effect, tint, Theme.TextPrimary, Theme.TextSecondary, MaterialComposition.SampleLength(r.Width, scale) * MaterialComposition.SampleLength(r.Height, scale));
                area += MaterialComposition.SampleLength(r.Width, scale) * MaterialComposition.SampleLength(r.Height, scale); blur |= effect == 2; any |= effect != 0;
                _effective[i] = r with { Effect = effect, Opacity = MaterialPolicy.Opacity(tint, Theme.TextPrimary, Theme.TextSecondary, effect, MaterialResources.Policy.Translucency) };
            }
            if (any && !_composition.Ensure(area, blur, scale))
            {
                bool tintOnly = blur && _composition.Ensure(area, false, scale);
                for (int i = 0; i < _materialCount; i++)
                {
                    var r = _effective[i]; uint tint = r.Role is 1 or 3 ? Theme.Panel : Theme.Raised;
                    int effect = tintOnly && r.Effect != 0 ? 1 : 0;
                    _effective[i] = r with { Effect = effect, Opacity = MaterialPolicy.Opacity(tint, Theme.TextPrimary, Theme.TextSecondary, effect, MaterialResources.Policy.Translucency) };
                }
            }
            _composition.Composition.Capture(surface.Pixels, surface.Width, surface.Height, content, _effective, _materialCount, Theme.WindowBackground, BackdropUnchanged);
        }
        internal override bool MaterialWhollyChanged => base.MaterialWhollyChanged || _composition?.Composition.WholeChanged == true;
        public override void DrawContent(Surface surface, Rect content)
        {
            if (content.W != _frameWidth || content.H != _frameHeight)
            { surface.FillRect(content, Theme.WindowBackground); return; }
            if (_composition is not null)
            {
                _composition.Composition.Compose(_fading ? _fadeMix! : _frame, surface.Pixels, surface.Width, surface.Height, content, _effective, _materialCount,
                    Theme.Panel, Theme.Raised, Theme.Panel, Theme.Raised);
                return;
            }
            Rect clipped = content.Intersect(surface.Clip);
            for (int y = clipped.Y; y < clipped.Bottom; y++)
            {
                int start = (y - content.Y) * _frameWidth + clipped.X - content.X;
                Array.Copy(_fading ? _fadeMix! : _frame, start, surface.Pixels, y * surface.Width + clipped.X, clipped.W);
            }
        }
        protected override void OnFocusChanged(bool focused) { _surface.Focused = focused; _surface.Send(new(2, focused ? 1 : 0, 0, 0, 0, 0)); }
        internal override void OnKeyEdges(ReadOnlySpan<ushort> edges) => _surface.KeyEdges(edges);
        internal override void ResetKeyEdges() => _surface.ResetKeys();
        public override void OnMouseDown(int x, int y) { EndFade("Input"); Pointer(4, x, y); }
        public override void OnMouseUp(int x, int y) => Pointer(5, x, y);
        public override void OnSecondaryPress(int x, int y)
        {
            if (!_surface.SecondaryPresses) { return; }
            EndFade("Input"); _surface.Send(new(12, 2, Math.Clamp(x, 0, _surface.Width - 1), Math.Clamp(y, 0, _surface.Height - 1), 0, 0));
        }
        /// <summary>Input extension bit 8 (kernel 0.0.67): middle presses arrive as event 12, code 3.</summary>
        public override void OnMiddlePress(int x, int y)
        {
            if (!_surface.MiddlePresses) { return; }
            EndFade("Input"); _surface.Send(new(12, 3, Math.Clamp(x, 0, _surface.Width - 1), Math.Clamp(y, 0, _surface.Height - 1), PointerModifiers(), 0));
        }
        public override void OnMouseDrag(int x, int y) => Pointer(6, x, y);
        public override void OnPointerMove(int x, int y) => _surface.SendPointerMove(Math.Clamp(x, 0, _surface.Width - 1), Math.Clamp(y, 0, _surface.Height - 1));
        public override void OnPointerLeave() => _surface.SendPointerLeave();
        private void Pointer(int type, int x, int y) => _surface.Send(new(type, 1, Math.Clamp(x, 0, _surface.Width - 1), Math.Clamp(y, 0, _surface.Height - 1), PointerModifiers(), 0));
        /// <summary>Shift, Control and Alt held during a click, for surfaces using the input extension (627 bit 2);
        /// others keep receiving 0.</summary>
        private int PointerModifiers() => !_surface.SecondaryPresses ? 0
            : (Cosmos.Kernel.System.Keyboard.KeyboardManager.ShiftPressed ? 1 : 0) | (Cosmos.Kernel.System.Keyboard.KeyboardManager.ControlPressed ? 2 : 0)
            | (Cosmos.Kernel.System.Keyboard.KeyboardManager.AltPressed ? 4 : 0);
        public override void OnScrollAt(int delta, int x, int y) { EndFade("Input"); _surface.Send(new(8, Math.Clamp(delta, -120, 120), Math.Clamp(x, 0, Content.W-1), Math.Clamp(y, 0, Content.H-1), PointerModifiers(), 0)); }
        public override void OnKey(KeyEvent key)
        {
            EndFade("Input");
            int special = key.Key switch
            {
                ConsoleKeyEx.Escape => 1, ConsoleKeyEx.Enter => 2, ConsoleKeyEx.Backspace => 3,
                ConsoleKeyEx.Tab => 4, ConsoleKeyEx.LeftArrow => 5, ConsoleKeyEx.RightArrow => 6,
                ConsoleKeyEx.UpArrow => 7, ConsoleKeyEx.DownArrow => 8, ConsoleKeyEx.Delete => 9,
                ConsoleKeyEx.Home => 10, ConsoleKeyEx.End => 11, ConsoleKeyEx.PageUp => 12, ConsoleKeyEx.PageDown => 13, _ => 0
            };
            if (special == 0 && _surface.FunctionKeys)
            {
                special = key.Key switch
                {
                    ConsoleKeyEx.F1 => 14, ConsoleKeyEx.F2 => 15, ConsoleKeyEx.F3 => 16, ConsoleKeyEx.F4 => 17, ConsoleKeyEx.F5 => 18, ConsoleKeyEx.F6 => 19,
                    ConsoleKeyEx.F7 => 20, ConsoleKeyEx.F8 => 21, ConsoleKeyEx.F9 => 22, ConsoleKeyEx.F10 => 23, ConsoleKeyEx.F11 => 24, ConsoleKeyEx.F12 => 25,
                    ConsoleKeyEx.Insert => 26, _ => 0   // kernel 0.0.65 (Aurora's overwrite mode)
                };
            }
            int modifiers = ((key.Modifiers & ConsoleModifiers.Shift) != 0 ? 1 : 0)
                | ((key.Modifiers & ConsoleModifiers.Control) != 0 ? 2 : 0) | ((key.Modifiers & ConsoleModifiers.Alt) != 0 ? 4 : 0);
            int code = ProcessKeyEncoding.Text(key.KeyChar, key.Key.ToString(), modifiers);
            _surface.Focused = true; // keys reach only the focused window
            _surface.KeyDelivered((modifiers & 6) == 2 && special == 0 && (code == 'v' || code == 'V'));
            _surface.Send(new(3, code, 0, 0, modifiers, special));
        }
    }
}
