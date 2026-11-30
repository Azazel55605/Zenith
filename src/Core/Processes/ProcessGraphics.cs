using System.Threading;
using System;
using System.Buffers.Binary;
using System.Collections.Generic;

namespace Zenith.Core.Processes;

// No display or input device pointers cross this boundary. The trusted desktop
// owns admission, session identity, decorations, focus and event delivery.
internal interface IProcessGraphicsHost
{
    ProcessSurface? Open(int width, int height, string title, int format = 1);
}

internal readonly record struct ProcessGraphicsRequest(int Width, int Height, ulong Title, int Length, int Format = 1)
{
    public const int Bytes = 48;
    public static bool TryRead(ReadOnlySpan<byte> b, out ProcessGraphicsRequest r)
    {
        r = default;
        if (b.Length != Bytes || !((BinaryPrimitives.ReadUInt32LittleEndian(b) == 1 && BinaryPrimitives.ReadUInt32LittleEndian(b[4..]) == 0)
                || (BinaryPrimitives.ReadUInt32LittleEndian(b) == 2 && BinaryPrimitives.ReadUInt32LittleEndian(b[4..]) == 1))
            || BinaryPrimitives.ReadUInt64LittleEndian(b[32..]) != 0
            || BinaryPrimitives.ReadUInt64LittleEndian(b[40..]) != 0) { return false; }
        uint w = BinaryPrimitives.ReadUInt32LittleEndian(b[8..]), h = BinaryPrimitives.ReadUInt32LittleEndian(b[12..]);
        ulong n = BinaryPrimitives.ReadUInt64LittleEndian(b[24..]);
        if (w is < 160 or > 640 || h is < 100 or > 480 || n is < 1 or > 80) { return false; }
        r = new((int)w, (int)h, BinaryPrimitives.ReadUInt64LittleEndian(b[16..]), (int)n, BinaryPrimitives.ReadUInt32LittleEndian(b) == 2 ? 2 : 1); return true;
    }
}

// Stable v1 events, independent of Cosmos enums. Key code is Unicode text;
// extra holds a stable special-key code. Pointer coordinates are content-local.
internal readonly record struct ProcessGraphicsEvent(int Type, int Code, int X, int Y, int Modifiers, int Extra)
{
    public const int Bytes = 24;
    public const int PhysicalKeyDown = 14, PhysicalKeyUp = 15;
    public byte[] Encode()
    {
        byte[] b = new byte[Bytes];
        int[] words = { Type, Code, X, Y, Modifiers, Extra };
        for (int i = 0; i < words.Length; i++) { BinaryPrimitives.WriteInt32LittleEndian(b.AsSpan(i * 4), words[i]); }
        return b;
    }
}

internal sealed class ProcessSurface : IDisposable
{
    private readonly object _gate = new();
    private readonly Queue<ProcessGraphicsEvent> _events = new();
    private int[] _pixels;
    private ProcessMaterialRegion[] _materials = Array.Empty<ProcessMaterialRegion>();
    public int Format { get; }
    /// <summary>The program that opened it (Observatory's Apps page groups windows by it).</summary>
    public int OwnerPid { get; set; }
    public string? AppId { get; set; }
    public uint? WorkspaceId { get; set; }
    private (int X, int Y, int Width, int Height, int Rise)? _fade;
    private bool _dirty = true, _closed, _disposed, _unsaved, _closeIntent, _presented, _presentedAtSize;
    private bool _pointerMotion, _movePending;
    private int _moveX, _moveY;
    public bool Unsaved { get { lock (_gate) { return _unsaved; } } }
    public ProcessSurface(int width, int height, string title, int format = 1)
    { Width = width; Height = height; _title = title; Format = format; _pixels = new int[width * height];
      if (format == 2) { Array.Fill(_pixels, unchecked((int)0xff000000)); } }
    public int Width { get; private set; }
    public int Height { get; private set; }
    // Protocol/overflow bounds, not a desktop size. Actual admission also uses a
    // byte budget, so 4K/8K need no per-application build-time framebuffer.
    public const int MaximumWidth = 16384, MaximumHeight = 16384;
    public const int MaximumPixels = 32 * 1024 * 1024;
    public bool DynamicFramebuffer { get; private set; }
    public void EnableFramebuffer() { lock (_gate) { DynamicFramebuffer = true; } }
    private int _requestedWidth, _requestedHeight;
    private ulong _sizeGeneration;
    private bool _resizeEvent;
    public bool Resizable { get; private set; }
    /// <summary>Viewport flag 2 of call 614 (kernel 0.0.84): the client lays out down to
    /// <see cref="CompactWidth"/> x <see cref="CompactHeight"/>, so tiles can be smaller than the usual minimum.</summary>
    public bool Compact { get; private set; }
    public const int MinimumWidth = 600, MinimumHeight = 480, CompactWidth = 320, CompactHeight = 240;
    public (int Width, int Height) Minimum { get { lock (_gate) { return Compact ? (CompactWidth, CompactHeight) : (MinimumWidth, MinimumHeight); } } }
    public int EnableResize(bool compact = false)
    {
        lock (_gate)
        {
            if (_closed || _disposed) { return -32; }
            if (!Resizable) { Resizable = true; _requestedWidth = Width; _requestedHeight = Height; _sizeGeneration = 1; }
            Compact |= compact;
            return 0;
        }
    }
    public int EnablePointerMotion(int bits = 1)
    {
        lock (_gate)
        {
            if (_closed || _disposed) { return -32; }
            _pointerMotion = true; SecondaryPresses |= (bits & 2) != 0; FunctionKeys |= (bits & 4) != 0; MiddlePresses |= (bits & 8) != 0; return 0;
        }
    }
    /// <summary>Input extension (627 bit 2): right-button presses arrive as event 12, code 2.</summary>
    public bool SecondaryPresses { get; private set; }
    /// <summary>Input extension (627 bit 4): F1..F12 arrive as key extras 14..25.</summary>
    public bool FunctionKeys { get; private set; }
    /// <summary>Input extension (627 bit 8, kernel 0.0.67): middle-button presses arrive as event 12, code 3.</summary>
    public bool MiddlePresses { get; private set; }
    // One replaceable pending position outside the bounded queue: motion can never
    // evict keys or clicks, and a busy pointer costs a client one event per poll.
    public void SendPointerMove(int x, int y)
    {
        lock (_gate)
        {
            if (!_pointerMotion || _closed || _disposed) { return; }
            _moveX = x; _moveY = y; _movePending = true; Monitor.PulseAll(_gate); WakeSignal.Request();
        }
    }
    public void SendPointerLeave() => SendPointerMove(-1, -1);
    public void RequestResize(int width, int height)
    {
        lock (_gate)
        {
            int minimumWidth = Compact ? CompactWidth : MinimumWidth, minimumHeight = Compact ? CompactHeight : MinimumHeight;
            if (!Resizable || _closed || _disposed || width < minimumWidth || height < minimumHeight || width > MaximumWidth || height > MaximumHeight
                || (long)width * height > MaximumPixels || (width == _requestedWidth && height == _requestedHeight) || _sizeGeneration == ulong.MaxValue) { return; }
            _requestedWidth = width; _requestedHeight = height; _sizeGeneration++; _resizeEvent = true; Monitor.PulseAll(_gate); WakeSignal.Request();
        }
    }
    public byte[] Viewport()
    {
        lock (_gate)
        {
            byte[] b = new byte[32];
            BinaryPrimitives.WriteUInt32LittleEndian(b, 1);
            BinaryPrimitives.WriteUInt32LittleEndian(b.AsSpan(4), Resizable ? 3U : 0U);
            BinaryPrimitives.WriteInt32LittleEndian(b.AsSpan(8), Resizable ? _requestedWidth : Width);
            BinaryPrimitives.WriteInt32LittleEndian(b.AsSpan(12), Resizable ? _requestedHeight : Height);
            BinaryPrimitives.WriteUInt64LittleEndian(b.AsSpan(16), _sizeGeneration);
            BinaryPrimitives.WriteInt32LittleEndian(b.AsSpan(24), DynamicFramebuffer ? MaximumWidth : 1920);
            BinaryPrimitives.WriteInt32LittleEndian(b.AsSpan(28), DynamicFramebuffer ? MaximumHeight : 1200);
            return b;
        }
    }
    public int AcceptResize(ReadOnlySpan<byte> request)
    {
        lock (_gate)
        {
            if (_closed || _disposed) { return -32; }
            if (!Resizable || request.Length != 24 || BinaryPrimitives.ReadUInt32LittleEndian(request) != 1
                || BinaryPrimitives.ReadUInt32LittleEndian(request[4..]) != 0) { return -22; }
            int width = BinaryPrimitives.ReadInt32LittleEndian(request[8..]), height = BinaryPrimitives.ReadInt32LittleEndian(request[12..]);
            if (width != _requestedWidth || height != _requestedHeight || BinaryPrimitives.ReadUInt64LittleEndian(request[16..]) != _sizeGeneration) { return -11; }
            if (width == Width && height == Height) { return 0; }
            var pixels = new int[width * height]; Array.Fill(pixels, unchecked((int)0xff000000));
            _fade = null; Width = width; Height = height; _pixels = pixels; _materials = Array.Empty<ProcessMaterialRegion>(); _dirty = _presentedAtSize = false;
            return 0;
        }
    }
    private bool _resizeRefused;
    public int RefuseResize()
    {
        lock (_gate)
        {
            if (_closed || _disposed) { return -32; }
            _requestedWidth = Width; _requestedHeight = Height;
            _resizeRefused = true; _resizeEvent = false; return 0;
        }
    }
    public bool TakeResizeRefusal() { lock (_gate) { bool value = _resizeRefused; _resizeRefused = false; return value; } }
    public (int Width, int Height) FrameSize { get { lock (_gate) { return (Width, Height); } } }
    private string _title;
    public string Title { get { lock (_gate) { return _title; } } }
    /// <summary>A title the client sets later, such as the running command: bounded, and never control or direction characters.</summary>
    public int SetTitle(string title)
    {
        if (title.Length is < 1 or > 80) { return -22; }
        foreach (char c in title)
        { if (c < ' ' || c is >= '\u007f' and < '\u00a0' || c is >= '\u200b' and <= '\u200f' || c is >= '\u202a' and <= '\u202e' || c is >= '\u2066' and <= '\u2069' || char.IsSurrogate(c)) { return -22; } }
        lock (_gate) { if (_closed || _disposed) { return -32; } _title = title; }
        return 0;
    }
    public int Bytes => Width * Height * 4;
    public bool Ended { get { lock (_gate) { return _closed || _disposed; } } }
    public bool HasPresented { get { lock (_gate) { return _presented; } } }
    /// <summary>Whether the last frame has the size the desktop asked for (no resize waiting for the program).</summary>
    public bool PresentedAtRequestedSize { get { lock (_gate) { return _presentedAtSize && (!Resizable || (_requestedWidth == Width && _requestedHeight == Height)); } } }
    public int Present(byte[] bytes)
    {
        lock (_gate)
        {
            if (_closed || _disposed) { return -32; }
            if (bytes.Length != Bytes || Format != 1) { return -22; }
            // Opaque XRGB8888, fixed row stride. No shared client/compositor pages.
            System.Runtime.InteropServices.MemoryMarshal.Cast<byte, int>(bytes).CopyTo(_pixels);
            for (int i = 0; i < _pixels.Length; i++) { _pixels[i] |= unchecked((int)0xff000000); }
            _dirty = _presented = _presentedAtSize = true; return 0;
        }
    }
    public int PresentMaterials(byte[] bytes, ProcessMaterialRegion[] regions)
    {
        lock (_gate)
        {
            if (_closed || _disposed) { return -32; }
            if (Format != 2 || !ProcessMaterialRegion.Validate(regions, Width, Height, Resizable)
                || !ProcessMaterialRegion.ValidForeground(bytes, Width, Height, regions)) { return -22; }
            // Validate the complete frame before replacing anything. Caller buffers
            // and region arrays are never shared with compositor state.
            System.Runtime.InteropServices.MemoryMarshal.Cast<byte, int>(bytes).CopyTo(_pixels);
            _materials = (ProcessMaterialRegion[])regions.Clone(); _dirty = _presented = _presentedAtSize = true; return 0;
        }
    }
    /// <summary>Asks for the next presented frame to crossfade from the current one. Validated and fixed-size.</summary>
    public int RequestFade(ReadOnlySpan<byte> request)
    {
        int x = BinaryPrimitives.ReadInt32LittleEndian(request), y = BinaryPrimitives.ReadInt32LittleEndian(request[4..]);
        int width = BinaryPrimitives.ReadInt32LittleEndian(request[8..]), height = BinaryPrimitives.ReadInt32LittleEndian(request[12..]);
        int rise = BinaryPrimitives.ReadInt32LittleEndian(request[16..]), reserved = BinaryPrimitives.ReadInt32LittleEndian(request[20..]);
        lock (_gate)
        {
            if (_closed || _disposed) { return -32; }
            if (reserved != 0 || rise is < 0 or > 64 || x < 0 || y < 0 || width < 1 || height < 1 || width > Width - x || height > Height - y) { return -22; }
            _fade = (x, y, width, height, rise); return 0;
        }
    }
    /// <summary>The fade asked for, once its frame has been presented; a later request replaces an earlier one.</summary>
    public (int X, int Y, int Width, int Height, int Rise)? TakeFade()
    {
        lock (_gate)
        {
            if (!_dirty || _fade is null) { return null; }
            var fade = _fade; _fade = null; return fade;
        }
    }
    public bool CopyFrame(int[] destination, bool force)
        => CopyFrame(destination, force, null, out _);
    public bool CopyFrame(int[] destination, bool force, ProcessMaterialRegion[]? materials, out int count)
        => CopyFrame(destination, force, materials, out count, out _, out _, out _, out _);
    /// <summary>Copies a new frame and reports the rows [<paramref name="top"/>, <paramref name="bottom"/>) and
    /// columns [<paramref name="left"/>, <paramref name="right"/>) that differ from what
    /// <paramref name="destination"/> held: clients present whole frames, mostly to change a small part.
    /// An unchanged frame reports an empty range; changed material regions report the whole frame.</summary>
    public bool CopyFrame(int[] destination, bool force, ProcessMaterialRegion[]? materials, out int count,
        out int left, out int top, out int right, out int bottom)
    {
        lock (_gate)
        {
            count = 0; left = top = right = bottom = 0;
            if (_disposed || destination.Length != _pixels.Length || (!_dirty && !force)
                || (materials is not null && materials.Length < _materials.Length)) { return false; }
            int width = Math.Max(1, Width), rows = _pixels.Length / width;
            bool regions = materials is not null && !_materials.AsSpan().SequenceEqual(materials.AsSpan(0, _materials.Length));
            if (regions || rows * width != _pixels.Length) { left = 0; top = 0; right = width; bottom = rows; Array.Copy(_pixels, destination, _pixels.Length); }
            else
            {
                left = width; top = rows; right = 0; bottom = 0;
                for (int y = 0; y < rows; y++)
                {
                    var from = new ReadOnlySpan<int>(_pixels, y * width, width);
                    var to = new Span<int>(destination, y * width, width);
                    if (from.SequenceEqual(to)) { continue; }
                    int first = from.CommonPrefixLength(to), last = width;
                    while (last > first && from[last - 1] == to[last - 1]) { last--; }
                    left = Math.Min(left, first); right = Math.Max(right, last);
                    if (y < top) { top = y; }
                    bottom = y + 1;
                    from.Slice(first, last - first).CopyTo(to.Slice(first));
                }
                if (bottom == 0) { left = top = 0; }
            }
            if (materials is not null) { Array.Copy(_materials, materials, _materials.Length); count = _materials.Length; }
            _dirty = false; return true;
        }
    }
    public void Send(ProcessGraphicsEvent e)
    {
        lock (_gate)
        {
            if (_closed || _disposed) { return; }
            SendLocked(e);
        }
    }
    private void SendLocked(ProcessGraphicsEvent e)
    {
        if (_events.Count >= 64)
        {
            // Drop stale input and reset the client's held keys. A release
            // after this reset has no matching press. Close remains sticky.
            _events.Clear();
            if (_heldKeys is not null) { Array.Clear(_heldKeys); }
            _events.Enqueue(new(7, 0, 0, 0, 0, 0));
            if (e.Type is not (7 or ProcessGraphicsEvent.PhysicalKeyUp)) { _events.Enqueue(e); }
        }
        else { _events.Enqueue(e); }
        Monitor.PulseAll(_gate); WakeSignal.Request();
    }

    private bool[]? _heldKeys;
    public int EnableKeyEdges()
    {
        lock (_gate)
        {
            if (_closed || _disposed) { return -32; }
            _heldKeys ??= new bool[256];
            return 0;
        }
    }

    public void KeyEdges(ReadOnlySpan<ushort> batch)
    {
        lock (_gate)
        {
            if (_heldKeys is not bool[] held || !_focused || _closed || _disposed) { return; }
            foreach (ushort edge in batch)
            {
                int scan = edge & 255;
                bool pressed = edge < 256;
                if (held[scan] == pressed) { continue; }
                SendLocked(new(pressed ? ProcessGraphicsEvent.PhysicalKeyDown : ProcessGraphicsEvent.PhysicalKeyUp, scan, 0, 0, 0, 0));
                held[scan] = pressed;
            }
        }
    }

    private void ResetKeysLocked()
    {
        if (_heldKeys is not bool[] held || _closed || _disposed || Array.IndexOf(held, true) < 0) { return; }
        Array.Clear(held);
        SendLocked(new(7, 0, 0, 0, 0, 0));
    }
    public void ResetKeys() { lock (_gate) { ResetKeysLocked(); } }
    /// <summary>An idle client's poll waits here: any event, resize, move or close wakes it at
    /// once instead of after a fixed sleep, so input reaches a native app without delay.</summary>
    public void WaitForEvent(int milliseconds)
    {
        if (milliseconds <= 0) { return; }
        lock (_gate)
        {
            if (_closed || _disposed || _closeIntent || _resizeEvent || _events.Count > 0 || _movePending) { return; }
            Monitor.Wait(_gate, milliseconds);
        }
    }
    public ProcessGraphicsEvent Poll()
    {
        lock (_gate)
        {
            if (_closed || _disposed) { return new(1, 0, 0, 0, 0, 0); }
            if (_closeIntent) { _closeIntent = false; return new(9, 0, 0, 0, 0, 0); }
            if (_resizeEvent) { _resizeEvent = false; return new(10, 0, _requestedWidth, _requestedHeight, 0, 0); }
            if (_events.Count > 0) { return _events.Dequeue(); }
            if (_movePending) { _movePending = false; return new(11, 0, _moveX, _moveY, 0, 0); }
            return default;
        }
    }
    public int SetDirty(bool dirty) { lock (_gate) { if (_closed || _disposed) { return -32; } _unsaved = dirty; return 0; } }
    private bool _focused, _pasteGranted;
    /// <summary>Whether the window has the keyboard (set by the desktop); losing it withdraws a paste grant.</summary>
    public bool Focused
    {
        get { lock (_gate) { return _focused; } }
        set { lock (_gate) { _focused = value; if (!value) { _pasteGranted = false; ResetKeysLocked(); } } }
    }
    /// <summary>The desktop records each key it delivers: Ctrl+V grants one clipboard read (call 659), any other
    /// key withdraws it, so a program can read the clipboard only as the answer to that key.</summary>
    public void KeyDelivered(bool paste) { lock (_gate) { _pasteGranted = paste; } }
    public bool TakePaste() { lock (_gate) { bool granted = _pasteGranted && !_closed && !_disposed; _pasteGranted = false; return granted; } }
    public bool RequestClose()
    {
        lock (_gate)
        {
            if (_unsaved && !_disposed) { _closeIntent = true; Monitor.PulseAll(_gate); WakeSignal.Request(); return false; }
            _closed = true; _events.Clear(); Monitor.PulseAll(_gate); WakeSignal.Request(); return true;
        }
    }
    public void Dispose() { lock (_gate) { _disposed = true; _closed = true; _events.Clear(); _pixels = Array.Empty<int>(); _materials = Array.Empty<ProcessMaterialRegion>(); Monitor.PulseAll(_gate); WakeSignal.Request(); } }
}

/// <summary>Paces a client's frames: at most one present per interval, and the empty poll right after a
/// present does not wait again, so an animating client gets the whole interval instead of half of it.</summary>
internal sealed class FramePacer
{
    /// <summary>Presents at most every 4 ms (240 a second), the desktop's own frame limit.</summary>
    public const int IntervalMilliseconds = 4;
    /// <summary>An idle client wakes this often without an event, for its own timers (caret, refresh).</summary>
    public const int IdleMilliseconds = 16;
    private long _next = long.MinValue;
    private bool _presented;

    /// <summary>How long a present arriving at this time waits.</summary>
    public int Present(long now)
    {
        int delay = _next > now ? (int)Math.Min(_next - now, IntervalMilliseconds) : 0;
        _next = now + delay + IntervalMilliseconds;
        _presented = true;
        return delay;
    }

    /// <summary>How long a poll that found nothing waits.</summary>
    public int EmptyPoll()
    {
        if (!_presented) { return IdleMilliseconds; }
        _presented = false;
        return 0;
    }
}

internal readonly record struct NativeWindowPlacement(string AppId, uint? WorkspaceId);

internal sealed class ProcessGraphics : IDisposable
{
    public const int MaximumCalls = 65536;
    /// <summary>Per renewal minute; above what <see cref="FramePacer"/> allows, so only a stale budget can reach it.</summary>
    public const int MaximumPresents = 16000;
    public FramePacer Pacer { get; } = new();
    public ProcessTerminals Terminals { get; } = new();
    public IProcessTerminalHost? TerminalHost => _host as IProcessTerminalHost;
    private readonly IProcessGraphicsHost? _host;
    private ProcessSurface? _surface;
    private int _handle, _opens, _presents;
    private bool _disposed;
    public bool Live => _surface is { } surface && !surface.Ended;
    public bool OwnsLive(int handle) => handle == _handle && Live;
    public Func<bool>? RendererLifetime() => _surface is { } surface && !surface.Ended ? () => !surface.Ended : null;
    public void RenewBudget() { _presents = 0; }
    private readonly NativeWindowPlacement _placement;
    public ProcessGraphics(IProcessGraphicsHost? host, NativeWindowPlacement placement = default)
    { _host = host; _placement = placement; }
    public int Open(int width, int height, string title, int format = 1, int pid = 0)
    {
        if (_disposed) { return -9; }
        if (_host is null) { return -19; }
        if (_surface is not null || _opens >= 4) { return -24; }
        if (format is < 1 or > 2 || width is < 160 or > 640 || height is < 100 or > 480 || title.Length is < 1 or > 80) { return -22; }
        foreach (char c in title) { if (c < ' ' || c > '~') { return -22; } }
        var surface = _host.Open(width, height, title, format);
        if (surface is null) { return -19; }
        surface.AppId = _placement.AppId; surface.WorkspaceId = _placement.WorkspaceId;
        surface.OwnerPid = pid;
        _surface = surface; _handle = 20000 + ++_opens; return _handle;
    }
    public int EnableResize(int handle, bool compact = false) => handle != _handle || _surface is null ? -9 : _surface.EnableResize(compact);
    public int EnableKeyEdges(int handle) => handle != _handle || _surface is null ? -9 : _surface.EnableKeyEdges();
    public int EnablePointerMotion(int handle, int bits = 1) => handle != _handle || _surface is null ? -9 : _surface.EnablePointerMotion(bits);
    public byte[]? Viewport(int handle) => handle != _handle || _surface is null || _surface.Ended ? null : _surface.Viewport();
    public int AcceptResize(int handle, ReadOnlySpan<byte> request) => handle != _handle || _surface is null ? -9 : _surface.AcceptResize(request);
    public int RefuseResize(int handle) => handle != _handle || _surface is null ? -9 : _surface.RefuseResize();
    public void EnableFramebuffer() => _surface?.EnableFramebuffer();
    public int SetTitle(int handle, string title) => handle != _handle || _surface is null ? -9 : _surface.SetTitle(title);
    /// <summary>The most text 639/659 move at once: 1 MiB of UTF-8.</summary>
    public const int ClipboardBytes = 1 << 20;
    /// <summary>639: sets the session clipboard, only from the window that has the keyboard.</summary>
    public int CopyText(int handle, string text)
    {
        if (handle != _handle || _surface is null) { return -9; }
        if (_surface.Ended) { return -32; }
        if (!_surface.Focused) { return -1; }
        SessionClipboard.Text = text; return 0;
    }
    /// <summary>659: the clipboard as UTF-8, once per Ctrl+V the person pressed in this window; null with
    /// error -1 when they did not ask to paste, -61 when the clipboard is empty.</summary>
    public byte[]? PasteText(int handle, out int error)
    {
        error = -9;
        if (handle != _handle || _surface is null) { return null; }
        error = -1;
        if (!_surface.TakePaste()) { return null; }
        string text = SessionClipboard.Text;
        if (text.Length == 0) { error = -61; return null; }
        byte[] bytes = System.Text.Encoding.UTF8.GetBytes(text);
        error = 0; return bytes;
    }
    public int RequestFade(int handle, ReadOnlySpan<byte> request) => handle != _handle || _surface is null ? -9 : _surface.RequestFade(request);
    public int Dirty(int handle, bool dirty) => handle != _handle || _surface is null ? -9 : _surface.SetDirty(dirty);
    public int Size(int handle) => handle != _handle || _surface is null ? -9 : _presents >= MaximumPresents ? -27 : _surface.Bytes;
    public int Present(int handle, byte[] pixels)
    {
        if (handle != _handle || _surface is null) { return -9; }
        if (++_presents > MaximumPresents) { return -27; }
        return _surface.Present(pixels);
    }
    public bool SupportsMaterials => !_disposed && _host is not null;
    public int PresentMaterials(int handle, byte[] pixels, ProcessMaterialRegion[] regions)
    {
        if (handle != _handle || _surface is null) { return -9; }
        if (++_presents > MaximumPresents) { return -27; }
        return _surface.PresentMaterials(pixels, regions);
    }
    public ProcessGraphicsEvent? Poll(int handle) => handle == _handle && _surface is not null ? _surface.Poll() : null;
    public void WaitForEvent(int handle, int milliseconds) { if (handle == _handle) { _surface?.WaitForEvent(milliseconds); } }
    public int Close(int handle)
    {
        if (handle != _handle || _surface is null) { return -9; }
        _surface.Dispose(); _surface = null; return 0;
    }
    public void Dispose() { _disposed = true; Terminals.Dispose(); _surface?.Dispose(); _surface = null; }
}
