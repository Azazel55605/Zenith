using System;
using System.Diagnostics;
using System.IO;
using System.Net.Sockets;
using System.Runtime.InteropServices;
using System.Text;
using System.Threading;
using Zenith.Core.Storage;
using Zenith.Core.Time;

namespace Zenith.Core.Network;

/// <summary>Per-socket TLS state in a bounded shared allocator; C never calls back into managed code.</summary>
internal sealed unsafe class TlsConnection : IDisposable
{
    public const string TrustPath = "/etc/zenith/tls-ca.pem";
    private const int WantRead = -0x6900, WantWrite = -0x6880, PeerClosed = -0x7880;
    private readonly Socket _socket;
    private readonly Action _cancel, _ready;
    private readonly byte[] _wire = new byte[8192];
    // Mbed TLS's fixed allocator is shared with package signature verification.
    // Hold this lock for one native call only, never while waiting for socket I/O.
    internal static readonly object NativeGate = new();
    private int _channel = -1;
    public TlsConnection(Socket socket, string host, Action cancel, Action ready, bool webTrust, NetworkService.WebClientFiles? files = null)
    {
        _socket = socket; _cancel = cancel; _ready = ready;
        string? ca = files is null ? BoundedFile.ReadText(TrustPath, 4096) : files.Trust;
        if (!webTrust && ca is null) { throw new IOException("no TLS trust bundle; root must run tls trust FILE SHA256"); }
        _channel = Open(host, ca, webTrust);
        try
        {
            var timer = Stopwatch.StartNew();
            while (true)
            {
                Check(timer, 15000); int result;
                lock (NativeGate) { result = Handshake(_channel); }
                Drain();
                if (result == 0)
                {
                    uint flags;
                    lock (NativeGate) { flags = Verify(_channel); }
                    if (flags != 0) { throw new IOException("TLS certificate verification failed"); }
                    break;
                }
                Pump(result);
            }
        }
        catch { Dispose(); throw; }
    }
    public static void SelfTest()
    {
        int result;
        lock (NativeGate) { result = NativeSelfTest(); }
        if (result != 0) { throw new IOException("TLS primitive known-answer tests failed"); }
    }
    [DllImport("*", EntryPoint = "zenith_tls_selftest")]
    private static extern int NativeSelfTest();
    public static void ValidateTrust(string ca)
    {
        int handle = Open("trust.invalid", ca, false);
        lock (NativeGate) { Close(handle); }
    }
    private static int Open(string host, string? ca, bool webTrust)
    {
        byte[] roots = ca is null ? Array.Empty<byte>() : Encoding.ASCII.GetBytes(ca + "\0");
        byte[] name = Encoding.ASCII.GetBytes(host + "\0");
        DateTime now = SystemClock.UtcNow;
        fixed (byte* root = roots, hostname = name)
        {
            int result;
            lock (NativeGate) { result = NativeOpen(root, (nuint)roots.Length, hostname, now.Year, now.Month, now.Day, now.Hour, now.Minute, now.Second, webTrust ? 1 : 0); }
            if (result < 0) { throw new IOException("TLS initialization rejected trust/clock/entropy (code=" + result + ")"); }
            return result;
        }
    }
    public void Write(byte[] bytes)
    {
        int offset = 0; var timer = Stopwatch.StartNew();
        while (offset < bytes.Length)
        {
            Check(timer, 15000); int result;
            fixed (byte* p = bytes) { lock (NativeGate) { result = NativeWrite(_channel, p + offset, (nuint)(bytes.Length - offset)); } }
            Drain(); if (result > 0) { offset += result; continue; }
            Pump(result);
        }
    }
    public int Read(byte[] bytes, int maximum = 3000, TransferProfile? profile = null)
    {
        var timer = Stopwatch.StartNew();
        while (true)
        {
            Check(timer, maximum); int result;
            long recordStart = profile?.Mark() ?? 0;
            fixed (byte* p = bytes) { lock (NativeGate) { result = NativeRead(_channel, p, (nuint)bytes.Length); } }
            if (profile is not null) { profile.TlsTicks += TransferProfile.Since(recordStart); }
            Drain(); if (result > 0) { return result; }
            if (result == 0 || result == PeerClosed) { return 0; }
            Pump(result, profile);
        }
    }
    // A 16 KiB TLS record spans several wire reads. Give the decoder another
    // turn when ciphertext is already here, then yield to other browser sockets.
    internal int TryRead(byte[] bytes)
    {
        for (int attempt = 0; attempt < 4; attempt++)
        {
            _cancel(); _ready();
            int result;
            fixed (byte* p = bytes) { lock (NativeGate) { result = NativeRead(_channel, p, (nuint)bytes.Length); } }
            Drain();
            if (result > 0) { return result; }
            if (result == 0 || result == PeerClosed) { return 0; }
            if (!Pump(result, wait: false)) { break; }
        }
        return -11;
    }
    private void Check(Stopwatch timer, int maximum)
    { _cancel(); _ready(); if (timer.ElapsedMilliseconds > maximum) { throw new IOException("TLS operation timed out"); } }
    private void Drain()
    {
        while (true)
        {
            _cancel(); _ready(); int count;
            fixed (byte* p = _wire) { lock (NativeGate) { count = NativePull(_channel, p, (nuint)_wire.Length); } }
            if (count == 0) { return; }
            if (count < 0 || NetworkService.SendClient(_socket, _wire, count) != count) { throw new IOException("TLS transport write failed"); }
        }
    }
    private bool Pump(int result, TransferProfile? profile = null, bool wait = true)
    {
        // Drain() already made room in the output queue, so retry the pending
        // write immediately. A peer waiting for that write may send nothing.
        if (result == WantWrite) { return true; }
        if (result != WantRead) { throw new IOException("TLS handshake/record rejected (code=" + result + ")"); }
        // A nonfatal TLS alert can return WANT_READ with the next record already
        // queued. Let Mbed TLS consume it before taking another window from TCP.
        lock (NativeGate) { if (NativePendingInput(_channel) > 0) { return true; } }
        _cancel(); _ready();
        long receiveStart = profile?.Mark() ?? 0;
        int count = NetworkService.TryReceiveClient(_socket, _wire);
        if (count > 0)
        {
            int pushed;
            fixed (byte* p = _wire) { lock (NativeGate) { pushed = NativePush(_channel, p, (nuint)count); } }
            if (pushed < 0 || pushed != count) { throw new IOException("TLS receive queue exceeded or closed"); }
            profile?.AddReceive(receiveStart);
            return true;
        }
        else if (count == 0) { throw new IOException("TLS transport closed unexpectedly"); }
        else if (wait)
        {
            long waitStart = profile?.Mark() ?? 0;
            bool signalled = NetworkService.WaitForData(10);
            profile?.AddWait(waitStart, signalled);
        }
        return false;
    }
    public void Dispose()
    {
        lock (NativeGate)
        {
            if (_channel >= 0) { Close(_channel); _channel = -1; }
        }
    }
    [DllImport("*", EntryPoint = "zenith_tls_open")]
    private static extern int NativeOpen(byte* ca, nuint length, byte* hostname, int year, int month, int day, int hour, int minute, int second, int webTrust);
    [DllImport("*", EntryPoint = "zenith_tls_close")]
    private static extern void Close(int channel);
    [DllImport("*", EntryPoint = "zenith_tls_handshake")]
    private static extern int Handshake(int channel);
    [DllImport("*", EntryPoint = "zenith_tls_verify")]
    private static extern uint Verify(int channel);
    [DllImport("*", EntryPoint = "zenith_tls_read")]
    private static extern int NativeRead(int channel, byte* data, nuint length);
    [DllImport("*", EntryPoint = "zenith_tls_write")]
    private static extern int NativeWrite(int channel, byte* data, nuint length);
    [DllImport("*", EntryPoint = "zenith_tls_push")]
    private static extern int NativePush(int channel, byte* data, nuint length);
    [DllImport("*", EntryPoint = "zenith_tls_pending_input")]
    private static extern int NativePendingInput(int channel);
    [DllImport("*", EntryPoint = "zenith_tls_pull")]
    private static extern int NativePull(int channel, byte* data, nuint length);
}
