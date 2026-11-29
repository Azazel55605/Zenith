using System;
using System.Buffers.Binary;
using System.IO;
using Zenith.Core.Processes;

namespace Zenith.Tests;

public sealed class ProcessNetworkTests
{
    private sealed class Connection : IProcessConnection
    {
        public bool Closed;
        public bool BadRead, BadWrite, Waiting;
        public int Read(byte[] buffer) { if (Waiting) { return -11; } if (BadRead) { return buffer.Length + 1; } buffer.AsSpan().Fill(42); return buffer.Length; }
        public int Write(byte[] buffer) => BadWrite ? -1 : buffer.Length;
        public void Dispose() => Closed = true;
    }
    private sealed class Sink : IProcessDownload
    {
        public bool Closed, Committed, FailCommit;
        public int Bytes;
        public int Write(byte[] buffer) { Bytes += buffer.Length; return buffer.Length; }
        public void Commit(int expected) { if (FailCommit || expected != Bytes) { throw new IOException("mismatch"); } Committed = true; }
        public void Dispose() => Closed = true;
    }
    private sealed class Source : IProcessNetworkSource
    {
        public Connection Connection = new();
        public Sink Sink = new();
        public int Opens;
        public bool RefuseConnection;
        public string Status() => "network snapshot";
        public string Resolve(string host, string? server, int port) => "10.0.2.2";
        public long Echo(string host) => 7;
        public IProcessConnection Connect(string host, int port, bool secure, bool parallelWeb)
        {
            Opens++;
            if (RefuseConnection) { throw new IOException("connection refused"); }
            return Connection = new();
        }
        public IProcessDownload Download(string path, bool replace, int maximum, bool exact) => Sink = new();
        public void ThrowIfCancelled() { }
    }
    [Fact]
    public void HandlesBelongToAnInvocationAndNeverReuseAfterClose()
    {
        var firstSource = new Source(); var otherSource = new Source();
        using var first = new ProcessNetwork(firstSource); using var other = new ProcessNetwork(otherSource);
        int handle = first.Connect("host", 443, true);
        Assert.Equal(-9, other.Read(handle, new byte[10]));
        Assert.Equal(-9, other.Write(handle, new byte[10]));
        Assert.Equal(-9, other.Close(handle));
        Assert.Equal(-16, first.Connect("host", 443, true));
        Assert.Equal(0, first.Close(handle)); Assert.True(firstSource.Connection.Closed);
        int next = first.Connect("host", 80, false); Assert.True(next > handle);
        Assert.Equal(-9, first.Read(handle, new byte[10]));
        first.Close(next);
        for (int i = 2; i < 6; i++)
        {
            int handleAfterRedirect = first.Connect("host", 443, true);
            Assert.True(handleAfterRedirect > next);
            Assert.Equal(0, first.Close(handleAfterRedirect));
            next = handleAfterRedirect;
        }
        Assert.Equal(-28, first.Connect("host", 80, false));
    }
    [Fact]
    public void InteractiveWebConnectionsCanReopenAfterFailuresWithoutConsumingLegacyQuota()
    {
        var source = new Source();
        using var network = new ProcessNetwork(source, 7011);
        Assert.Equal(-13, network.ConnectWeb("host", 443, true, liveInteractive: false));
        Assert.Equal(-22, network.ConnectWeb("host", 0, true, liveInteractive: true));
        Assert.False(network.UsedWebSession);
        Assert.Equal(0, source.Opens);
        source.RefuseConnection = true;
        for (int i = 0; i <= ProcessNetwork.MaximumConnections; i++)
        {
            Assert.Throws<IOException>(() => network.ConnectWeb("offline", 443, true, liveInteractive: true));
        }
        source.RefuseConnection = false;

        byte[] request = new byte[ProcessNetwork.MaximumIo];
        int previous = 0;
        for (int i = 0; i < 32; i++)
        {
            int socket = network.ConnectWeb("host", 443, true, liveInteractive: true);
            Assert.True(socket > previous);
            Assert.Equal(-16, network.ConnectWeb("other", 80, false, liveInteractive: true));
            Assert.Equal(-16, network.Connect("other", 80, false));
            Assert.Equal(request.Length, network.Write(socket, request));
            Assert.Equal(-28, network.Write(socket, new byte[1]));
            Assert.Equal(request.Length, network.Read(socket, request));
            Assert.Equal(0, network.Close(socket));
            Assert.True(source.Connection.Closed);
            Assert.Equal(-9, network.Read(socket, request));
            previous = socket;
        }
        Assert.True(network.UsedWebSession);
        var totals = Assert.Single(ProcessNetwork.Programs(), u => u.Pid == 7011);
        Assert.Equal(0, totals.Connections);
        Assert.Equal(32L * request.Length, totals.Received);
        Assert.Equal(totals.Received, totals.Sent);
        for (int i = 0; i < ProcessNetwork.MaximumConnections; i++)
        {
            int socket = network.Connect("host", 443, true);
            Assert.True(socket > previous);
            Assert.Equal(0, network.Close(socket));
            previous = socket;
        }
        Assert.Equal(-28, network.Connect("host", 443, true));
        Assert.True(network.ConnectWeb("host", 443, true, liveInteractive: true) > previous);
    }
    [Fact]
    public void ParallelWebStreamsOwnTheirBudgetsAndAdmissions()
    {
        var source = new Source();
        using var network = new ProcessNetwork(source);
        int Open(bool interactive = true) => network.ConnectWeb("site", 443, true, interactive, parallel: true);
        Assert.Equal(-13, Open(false));
        int first = Open();
        Connection firstConnection = source.Connection;
        int second = Open();
        Assert.True(first > 0 && second > first);
        Assert.Equal(-11, Open());
        Assert.Equal(-16, network.ConnectWeb("site", 443, true, true));
        firstConnection.Waiting = true;
        byte[] bytes = new byte[ProcessNetwork.MaximumIo];
        Assert.Equal(-11, network.Read(first, bytes));
        Assert.Equal(bytes.Length, network.Read(second, bytes));
        Assert.Equal(bytes.Length, network.Write(first, bytes));
        Assert.Equal(-28, network.Write(first, new byte[1]));
        Assert.Equal(bytes.Length, network.Write(second, bytes));
        Assert.Equal(0, network.Close(first));
        Assert.True(firstConnection.Closed);
        Assert.False(source.Connection.Closed);
        Assert.Equal(-9, network.Read(first, bytes));
        Assert.True(Open() > second);
    }

    [Fact]
    public void TeardownReleasesConnectionAndAbortsUncommittedDownload()
    {
        var source = new Source(); var network = new ProcessNetwork(source);
        network.Connect("host", 443, true); network.Download("/home/user/a", false, 1024);
        Assert.Equal(-16, network.Download("/home/user/b", false, 1024));
        network.Dispose(); network.Dispose();
        Assert.True(source.Connection.Closed); Assert.True(source.Sink.Closed); Assert.False(source.Sink.Committed);
        Assert.Equal(-9, network.Connect("host", 80, false));
    }
    [Fact]
    public void CommitFailureRetainsAbortableHandleAndSuccessRetiresIt()
    {
        var source = new Source(); using var network = new ProcessNetwork(source);
        int handle = network.Download("/home/user/a", false, 1024);
        Assert.Equal(-9, network.Read(handle, new byte[1]));
        network.Write(handle, new byte[4]); source.Sink.FailCommit = true;
        Assert.Throws<IOException>(() => network.Commit(handle, 4));
        source.Sink.FailCommit = false; Assert.Equal(0, network.Commit(handle, 4));
        Assert.True(source.Sink.Committed); Assert.True(source.Sink.Closed);
        Assert.Equal(-9, network.Commit(handle, 4)); Assert.Equal(-9, network.Close(handle));
    }
    [Fact]
    public void BoundsAndProviderCountsAreCheckedBeforeAccounting()
    {
        var source = new Source(); using var network = new ProcessNetwork(source);
        Assert.Equal(-22, network.Connect("host", 0, false)); Assert.Equal(0, source.Opens);
        int handle = network.Connect("host", 80, false);
        Assert.Equal(-22, network.Read(handle, new byte[65537]));
        Assert.Equal(-22, network.Write(handle, new byte[65537]));
        Assert.Equal(65536, network.Write(handle, new byte[65536])); Assert.Equal(-28, network.Write(handle, new byte[1]));
        source.Connection.BadRead = true; Assert.Throws<IOException>(() => network.Read(handle, new byte[10]));
        Assert.Equal(-22, network.Download("a", false, ProcessNetwork.MaximumTransfer + 1));
    }
    [Fact]
    public void BulkSocketMaySendMoreThan64KiBWithinItsInvocationBudget()
    {
        using var network = new ProcessNetwork(new Source());
        int fd = network.Connect("files", 445, false, bulk: true);
        Assert.True(network.IsConnection((ulong)fd));
        byte[] block = new byte[ProcessNetwork.MaximumIo];
        int budget = 2 * ProcessNetwork.MaximumTransfer;
        while (budget >= block.Length) { Assert.Equal(block.Length, network.Write(fd, block)); budget -= block.Length; }
        Assert.Equal(budget, network.Write(fd, new byte[budget]));
        Assert.Equal(-28, network.Write(fd, new byte[1]));
        Assert.Equal(0, network.Close(fd));
        Assert.False(network.IsConnection((ulong)fd));
        int next = network.Connect("files", 445, false, bulk: true);
        Assert.Equal(-28, network.Write(next, new byte[1]));
    }
    [Fact]
    public void PartialReadsAtTheAggregateLimitAndFailedWritesRemainBounded()
    {
        var source = new Source(); using var network = new ProcessNetwork(source);
        int handle = network.Connect("host", 443, true);
        byte[] block = new byte[65536]; int remaining = 2 * (ProcessNetwork.MaximumTransfer + 8192);
        while (remaining >= block.Length) { Assert.Equal(block.Length, network.Read(handle, block)); remaining -= block.Length; }
        Assert.Equal(remaining, network.Read(handle, block));
        Assert.Equal(-28, network.Read(handle, new byte[1]));
        source.Connection.BadWrite = true; Assert.Throws<IOException>(() => network.Write(handle, new byte[1]));
    }
    [Fact]
    public void BrowserReadAllowanceRenewsOnlyWhenOpeningAnotherSocket()
    {
        using var network = new ProcessNetwork(new Source());
        int socket = network.ConnectWeb("site", 443, true, liveInteractive: true);
        var chunk = new byte[ProcessNetwork.MaximumIo];
        int remaining = 2 * (ProcessNetwork.MaximumTransfer + 8192);
        while (remaining > chunk.Length)
        {
            Assert.Equal(chunk.Length, network.Read(socket, chunk));
            remaining -= chunk.Length;
        }
        Assert.Equal(remaining, network.Read(socket, chunk));
        Assert.Equal(-28, network.Read(socket, chunk));
        Assert.Equal(0, network.Close(socket));
        int next = network.ConnectWeb("site", 443, true, liveInteractive: true);
        Assert.Equal(chunk.Length, network.Read(next, chunk));
        Assert.Equal(0, network.Close(next));
        int ordinary = network.Connect("site", 443, true);
        Assert.Equal(chunk.Length, network.Read(ordinary, chunk));
    }
    [Fact]
    public void MetadataCallsAndDiagnosticTextAreBounded()
    {
        using var network = new ProcessNetwork(new Source());
        Assert.Equal("10.0.2.2", network.Resolve("host", null, 53)); Assert.Equal(7, network.Echo("host"));
        for (int i = 2; i < 32; i++) { Assert.Equal("network snapshot", network.Status()); }
        Assert.Throws<IOException>(() => network.Status());
        network.Error(new string('x', 1024)); Assert.Equal(512, network.LastError.Length);
    }
    private static byte[] Request(uint operation, uint flags = 0, ulong input = 0, ulong length = 0,
        ulong target = 0, ulong targetLength = 0, ulong output = 0, ulong capacity = 0, ulong value = 0, ulong extra = 0)
    {
        byte[] bytes = new byte[80]; BinaryPrimitives.WriteUInt32LittleEndian(bytes, operation); BinaryPrimitives.WriteUInt32LittleEndian(bytes.AsSpan(4), flags);
        ulong[] fields = { input, length, target, targetLength, output, capacity, value, extra };
        for (int i = 0; i < fields.Length; i++) { BinaryPrimitives.WriteUInt64LittleEndian(bytes.AsSpan(8 + i * 8), fields[i]); }
        return bytes;
    }
    [Fact]
    public void ControlRequestRejectsUnknownFlagsUnusedPointersAndOversizedFields()
    {
        Assert.True(ProcessNetworkRequest.TryRead(Request(1, output: 0x400000, capacity: 4096), out _));
        Assert.True(ProcessNetworkRequest.TryRead(Request(2, input: 0x400000, length: 4, output: 0x401000, capacity: 16, value: 53), out _));
        Assert.True(ProcessNetworkRequest.TryRead(Request(4, flags: 1, input: 0x400000, length: 4, value: 443), out _));
        Assert.True(ProcessNetworkRequest.TryRead(Request(7, value: 10000, extra: 65536), out _));
        Assert.True(ProcessNetworkRequest.TryRead(Request(5, flags: 3, input: 1, length: 5, value: 0), out _));
        Assert.True(ProcessNetworkRequest.TryRead(Request(8, input: 1, length: 4, value: 445), out _));
        Assert.True(ProcessNetworkRequest.TryRead(Request(9, output: 1, capacity: 64), out _));
        Assert.True(ProcessNetworkRequest.TryRead(Request(10, input: 1, length: 32, output: 2, capacity: 4096), out _));
        Assert.True(ProcessNetworkRequest.TryRead(Request(11, flags: 1, input: 1, length: 4, value: 443), out _));
        Assert.True(ProcessNetworkRequest.TryRead(Request(11, flags: 0, input: 1, length: 4, value: 80), out _));
        Assert.True(ProcessNetworkRequest.TryRead(Request(12, flags: 1, input: 1, length: 4, value: 443), out _));
        foreach (byte[] malformed in new[] {
            Request(13), Request(12, flags: 3, input: 1, length: 4, value: 443), Request(0), Request(8), Request(8, flags: 1, input: 1, length: 4, value: 445),
            Request(9, output: 1, capacity: 65), Request(9, input: 1, length: 4, output: 1, capacity: 1),
            Request(10, output: 2, capacity: 5), Request(11, input: 1, length: 254, value: 80),
            Request(11, flags: 2, input: 1, length: 4, value: 443), Request(11, input: 1, length: 4, value: 65536),
            Request(11, input: 1, length: 4, value: 443, output: 1, capacity: 16), Request(12),
            Request(5, flags: 4, input: 1, length: 4), Request(1, output: 1, capacity: 4097), Request(1, flags: 1, output: 1, capacity: 16),
            Request(4, input: 1, length: 254, value: 443), Request(4, input: 1, length: 1, value: 65536),
            Request(3, input: 1, length: 1, output: 1, capacity: 16), Request(6, input: 1, length: 1, output: 1, capacity: 16),
            Request(2, input: 1, length: 1, target: 1, output: 1, capacity: 16, value: 53),
            Request(7, value: 9999), Request(5, input: 1, length: 1, value: ulong.MaxValue), new byte[79] })
        { Assert.False(ProcessNetworkRequest.TryRead(malformed, out _)); }
        byte[] reserved = Request(1, output: 1, capacity: 16); reserved[72] = 1;
        Assert.False(ProcessNetworkRequest.TryRead(reserved, out _));
    }
}
