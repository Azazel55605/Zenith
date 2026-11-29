using System;
using System.Collections.Generic;

namespace Zenith.Core.Processes;

/// <summary>Channels and handles belong to a single coordinator. A closing
/// child occupies its slot until the invocation has finished tearing down.</summary>
internal sealed class ProcessRenderers
{
    public const int MaximumChildren = 2;
    private readonly Dictionary<int, ProcessRenderer> _children = new();
    private int _last;
    public ProcessRenderer? Start(Func<bool> ownerLive)
    {
        int stale = 0;
        foreach (var pair in _children)
            if (pair.Value.Closed && pair.Value.Status > 0) { stale = pair.Key; break; }
        if (stale != 0) _children.Remove(stale);
        if (_children.Count >= MaximumChildren || _last == int.MaxValue) return null;
        var child = new ProcessRenderer(++_last, ownerLive);
        _children.Add(child.Handle, child);
        return child;
    }
    public ProcessRenderer? Find(ulong handle) =>
        handle <= int.MaxValue && _children.TryGetValue((int)handle, out var child) && !child.Closed ? child : null;
    public void Stop()
    {
        foreach (var child in _children.Values) child.Close();
        _children.Clear();
    }
}

internal sealed class ProcessRenderer(int handle, Func<bool> ownerLive)
{
    public const int MaximumMessage = 256 * 1024;
    private sealed class Messages
    {
        private readonly byte[]?[] _slots = new byte[4][];
        private readonly int[] _lengths = new int[4];
        private int _first, _count;
        public int Send(int size, Action<byte[], int> copy)
        {
            if (_count == _slots.Length) return -11;
            int i = (_first + _count) % _slots.Length;
            if (_slots[i] is not byte[] data || data.Length < size) _slots[i] = data = new byte[size];
            copy(data, size);
            _lengths[i] = size;
            _count++;
            return size;
        }
        public int Receive(int capacity, Action<byte[], int> copy, bool ended)
        {
            if (_count == 0) return ended ? -32 : -11;
            int length = _lengths[_first];
            if (length > capacity) return -90;
            copy(_slots[_first]!, length);
            _first = (_first + 1) % _slots.Length;
            _count--;
            return length;
        }
    }
    private readonly object _gate = new();
    private readonly Messages _requests = new(), _responses = new();
    private bool _closed, _cancelled;
    private int _status;
    private RendererDocument? _grant;
    public int Handle { get; } = handle;
    public bool Closed { get { lock (_gate) return _closed; } }
    public int Status { get { lock (_gate) return _status; } }
    public bool Live { get { lock (_gate) { return !_closed && !_cancelled && ownerLive(); } } }
    public void Cancel() { lock (_gate) _cancelled = true; }
    public void Close() { lock (_gate) { _closed = true; _grant = null; } }
    public void Exited(int code) { lock (_gate) { _status = 1 + Math.Clamp(code, 0, 255); _grant = null; } }
    public int Grant(RendererDocument? document)
    {
        lock (_gate)
        {
            if (_closed || _cancelled || _status != 0) return -32;
            _grant = document;
            return 0;
        }
    }
    public RendererDocument? Document(string path)
    {
        lock (_gate) return !_closed && _grant?.Path == path ? _grant : null;
    }
    public int Message(bool child, bool send, int bytes, Action<byte[], int> copy)
    {
        if (bytes is < 1 or > MaximumMessage) return -22;
        lock (_gate)
        {
            if (_closed || _cancelled && (child || send)) return -32;
            var fifo = child == send ? _responses : _requests;
            if (send && _status != 0) return -32;
            return send ? fifo.Send(bytes, copy) : fifo.Receive(bytes, copy, _status != 0);
        }
    }
}

internal sealed record RendererDocument(string Path, byte[] Bytes, ProcessFileInfo Info)
{
    public object Token { get; } = new();
}
