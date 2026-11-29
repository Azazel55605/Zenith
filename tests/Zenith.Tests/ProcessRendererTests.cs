using System;
using Zenith.Core.Processes;

namespace Zenith.Tests;

public class ProcessRendererTests
{
    [Fact]
    public void QueueHasBoundedAtomicMessagesInBothDirections()
    {
        var endpoint = new ProcessRenderer(1, () => true);
        for (byte i = 0; i < 4; i++)
            Assert.Equal(8, endpoint.Message(false, true, 8, (buf, n) => buf.AsSpan(0, n).Fill(i)));
        Assert.Equal(-11, endpoint.Message(false, true, 1, (_, _) => Assert.Fail()));
        Assert.Equal(-90, endpoint.Message(true, false, 7, (_, _) => Assert.Fail()));
        Assert.Equal(-11, endpoint.Message(false, false, 8, (_, _) => Assert.Fail()));
        for (byte i = 0; i < 4; i++)
            Assert.Equal(8, endpoint.Message(true, false, 8, (buf, n) => Assert.All(buf[..n], value => Assert.Equal(i, value))));
        Assert.Equal(1, endpoint.Message(true, true, 1, (buf, _) => buf[0] = 42));
        endpoint.Exited(139);
        Assert.Equal(140, endpoint.Status);
        Assert.Equal(1, endpoint.Message(false, false, 1, (buf, _) => Assert.Equal(42, buf[0])));
        Assert.Equal(-32, endpoint.Message(false, false, 1, (_, _) => Assert.Fail()));
        Assert.Equal(-22, endpoint.Message(false, true, ProcessRenderer.MaximumMessage + 1, (_, _) => Assert.Fail()));
    }

    [Fact]
    public void CloseRetainsTheSlotUntilTheChildActuallyExits()
    {
        bool live = true;
        var browser = new ProcessRenderers();
        var a = browser.Start(() => live)!;
        var b = browser.Start(() => live)!;
        Assert.NotEqual(a.Handle, b.Handle);
        Assert.Null(browser.Start(() => true));
        a.Close();
        Assert.Null(browser.Find((ulong)a.Handle));
        Assert.Null(browser.Start(() => true));
        a.Exited(130);
        var replacement = browser.Start(() => live)!;
        Assert.True(replacement.Handle > b.Handle);
        b.Cancel();
        Assert.Same(b, browser.Find((ulong)b.Handle));
        Assert.False(b.Live);
        live = false;
        Assert.False(replacement.Live);
        browser.Stop();
        Assert.True(replacement.Closed);
    }

    [Fact]
    public void GrantOnlyNamesOneDocumentAndCanBeRevoked()
    {
        var endpoint = new ProcessRenderer(1, () => true);
        var grant = new RendererDocument("/selected.html", new byte[] { 42 }, new(1, 0x81a4, 1000, 1000));
        Assert.Equal(0, endpoint.Grant(grant));
        Assert.Null(endpoint.Document("/other.html"));
        Assert.Same(grant, endpoint.Document("/selected.html"));
        Assert.Equal(0, endpoint.Grant(null));
        Assert.Null(endpoint.Document("/selected.html"));
        endpoint.Close();
        Assert.Equal(-32, endpoint.Grant(grant));
    }
}
