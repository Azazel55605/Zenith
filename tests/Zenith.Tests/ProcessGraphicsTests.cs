using System;
using System.Collections.Generic;
using System.Buffers.Binary;
using Zenith.Core.Processes;

namespace Zenith.Tests;

public sealed class ProcessGraphicsTests
{
    [Fact]
    public void ResizeRefusalKeepsThePresentedViewportAndDoesNotEndTheClient()
    {
        using var surface = new ProcessSurface(640, 480, "refusal", 2);
        Assert.Equal(0, surface.EnableResize());
        surface.RequestResize(3840, 2160);
        Assert.Equal(0, surface.RefuseResize());
        Assert.Equal((640, 480), surface.FrameSize);
        Assert.True(surface.TakeResizeRefusal());
        Assert.False(surface.TakeResizeRefusal());
        Assert.False(surface.Ended);
        surface.RequestResize(3840, 2160);
        byte[] viewport = surface.Viewport();
        Assert.Equal(3840, BinaryPrimitives.ReadInt32LittleEndian(viewport.AsSpan(8)));
    }
    [Fact]
    public void OnlyCompactSurfacesAcceptViewportsBelowTheUsualMinimum()
    {
        static byte[] Accept(byte[] viewport)
        {
            var r = new byte[24];
            BinaryPrimitives.WriteUInt32LittleEndian(r, 1);
            viewport.AsSpan(8, 8).CopyTo(r.AsSpan(8));
            viewport.AsSpan(16, 8).CopyTo(r.AsSpan(16));
            return r;
        }
        using var usual = new ProcessSurface(640, 480, "usual");
        Assert.Equal(0, usual.EnableResize());
        Assert.Equal((600, 480), usual.Minimum);
        usual.RequestResize(433, 676);
        Assert.Equal(640, BinaryPrimitives.ReadInt32LittleEndian(usual.Viewport().AsSpan(8)));

        using var compact = new ProcessSurface(640, 480, "compact");
        Assert.Equal(0, compact.EnableResize(compact: true));
        Assert.Equal((320, 240), compact.Minimum);
        compact.RequestResize(319, 400);
        Assert.Equal(640, BinaryPrimitives.ReadInt32LittleEndian(compact.Viewport().AsSpan(8)));
        compact.RequestResize(433, 240);
        Assert.Equal(0, compact.AcceptResize(Accept(compact.Viewport())));
        Assert.Equal((433, 240), compact.FrameSize);
    }
    private sealed class Host : IProcessGraphicsHost
    {
        public readonly List<ProcessSurface> Surfaces = new();
        public ProcessSurface Open(int width, int height, string title, int format = 1)
        { var s = new ProcessSurface(width, height, title, format); Surfaces.Add(s); return s; }
    }
    [Fact]
    public void RendererLifetimeFollowsTheOriginalSurfaceAcrossWindowReplacement()
    {
        using var g = new ProcessGraphics(new Host());
        Assert.Null(g.RendererLifetime());
        int first = g.Open(160, 100, "First");
        var live = g.RendererLifetime()!;
        Assert.True(live());
        Assert.Equal(0, g.Close(first));
        Assert.True(g.Open(160, 100, "Second") > first);
        Assert.False(live());
        Assert.True(g.RendererLifetime()!());
    }
    private sealed class FakeTerminal : IProcessTerminal
    {
        public int Keys, Columns, Rows; public bool Closed;
        public void Key(int code, int modifiers, int extra) => Keys++;
        public int Read(Span<byte> destination) { destination[0] = 65; return 1; }
        public byte[] State() => new byte[24];
        public void Resize(int columns, int rows) { Columns = columns; Rows = rows; }
        public void Close() => Closed = true;
        public void Copy(string text) { }
        public void Paste() { }
    }
    private sealed class FakeTerminalHost : IProcessTerminalHost
    {
        public readonly List<FakeTerminal> Opened = new();
        public IProcessTerminal? OpenTerminal(int columns, int ownerPid) { var t = new FakeTerminal(); Opened.Add(t); return t; }
    }
    [Fact]
    public void TerminalSessionsAreBoundedCheckedAndEndWithTheProgram()
    {
        var host = new FakeTerminalHost(); var t = new ProcessTerminals();
        Assert.Equal(-22, t.Open(host, 5));
        Assert.Equal(-19, t.Open(null, 80));
        int first = t.Open(host, 80);
        Assert.Equal(ProcessTerminals.FirstHandle, first);
        for (int i = 1; i < ProcessTerminals.MaximumSessions; i++) { Assert.True(t.Open(host, 80) > 0); }
        Assert.Equal(-24, t.Open(host, 80));
        Assert.Equal(-9, t.Key(first - 1, new byte[12]));
        Assert.Equal(-9, t.Key(first + ProcessTerminals.MaximumSessions, new byte[12]));
        Assert.Equal(-22, t.Key(first, new byte[11]));
        Assert.Equal(0, t.Key(first, new byte[12]));
        Assert.Equal(1, host.Opened[0].Keys);
        Assert.Equal(-22, t.Resize(first, 5));
        Assert.Equal(0, t.Resize(first, 100));
        Assert.Equal(0, host.Opened[0].Rows);
        Assert.Equal(-22, t.Resize(first, 100, 513));
        Assert.Equal(0, t.Resize(first, 100, 30));
        Assert.Equal(30, host.Opened[0].Rows);
        Assert.Equal(0, t.Close(first));
        Assert.True(host.Opened[0].Closed);
        Assert.Equal(-9, t.Close(first));
        Assert.Null(t.State(first));
        Assert.Equal(first, t.Open(host, 80));                         // the slot is free again
        t.Dispose();
        Assert.All(host.Opened, o => Assert.True(o.Closed));           // nothing outlives the program
        Assert.Equal(-19, t.Open(host, 80));
    }
    [Fact]
    public void TerminalStateNeverSplitsACharacterAndIsBounded()
    {
        byte[] state = ProcessTerminalState.Encode(true, true, false, false, true, 3, new string('é', 600), "", "/root");
        Assert.Equal(ProcessTerminalState.Busy | ProcessTerminalState.Secret | ProcessTerminalState.Dropped, BinaryPrimitives.ReadInt32LittleEndian(state.AsSpan(4)));
        int prompt = BinaryPrimitives.ReadInt32LittleEndian(state.AsSpan(12));
        Assert.Equal(512, prompt);
        Assert.Equal(0, BinaryPrimitives.ReadInt32LittleEndian(state.AsSpan(16)));
        Assert.True(state.Length <= ProcessTerminals.StateBytes);
        Assert.Equal("/root", System.Text.Encoding.UTF8.GetString(state, 24 + prompt, 5));
    }
    [Fact]
    public void ClientProgramsStopBlockingOnlyWhileAlive()
    {
        var table = new ProcessTable();
        int client = table.Start("polaris", 0, () => { }), tool = table.Start("cat", 0, () => { });
        Assert.Equal(2, table.BlockingCount);
        table.MarkClient(client); table.MarkClient(client);            // marking twice counts once
        Assert.Equal(1, table.BlockingCount);
        Assert.Equal(2, table.ActiveCount);                            // it still takes a program slot
        table.Complete(client, 0);
        Assert.Equal(1, table.BlockingCount);
        table.Complete(tool, 0);
        Assert.Equal(0, table.BlockingCount);
    }
    [Fact]
    public void ClientTitlesAreBoundedAndCannotHideTheirDirection()
    {
        var surface = new ProcessSurface(160, 100, "start", 1);
        Assert.Equal(0, surface.SetTitle("pkg update \u2014 /root \u2014 Polaris"));
        Assert.Equal("pkg update \u2014 /root \u2014 Polaris", surface.Title);
        foreach (var bad in new[] { "", new string('x', 81), "a\nb", "\u0085", "a\u202eb", "a\u2066b", "a\u200bb", "\ud800" })
        { Assert.Equal(-22, surface.SetTitle(bad)); }
        Assert.Equal("pkg update \u2014 /root \u2014 Polaris", surface.Title);
        surface.Dispose();
        Assert.Equal(-32, surface.SetTitle("after"));
    }
    [Fact]
    public void FramePacerGivesAnAnimatingClientTheWholeInterval()
    {
        var pacer = new FramePacer(); const int idle = FramePacer.IdleMilliseconds, interval = FramePacer.IntervalMilliseconds;
        Assert.Equal(idle, pacer.EmptyPoll());                        // idle clients wait (an event wakes them sooner)
        Assert.Equal(0, pacer.Present(1000));                         // a frame after a pause goes at once
        Assert.Equal(0, pacer.EmptyPoll());                           // the poll after a present does not wait again...
        Assert.Equal(idle, pacer.EmptyPoll());                        // ...but the next one does
        Assert.Equal(interval - 2, pacer.Present(1002));              // only what is left of the interval
        Assert.Equal(0, pacer.EmptyPoll());
        Assert.Equal(interval, pacer.Present(1000 + interval));       // presents alone can never beat the interval
        Assert.Equal(interval, pacer.Present(1000 + interval));
    }

    [Fact]
    public void AnIdlePollWakesAsSoonAsInputArrives()
    {
        var surface = new ProcessSurface(160, 100, "wake", 1);
        var watch = System.Diagnostics.Stopwatch.StartNew();
        surface.WaitForEvent(30); Assert.True(watch.ElapsedMilliseconds >= 20);        // nothing pending: waits
        var sender = new System.Threading.Thread(() => { System.Threading.Thread.Sleep(50); surface.Send(new(3, 'a', 0, 0, 0, 0)); });
        watch.Restart(); sender.Start(); surface.WaitForEvent(5000);
        Assert.True(watch.ElapsedMilliseconds < 2000, "woke after " + watch.ElapsedMilliseconds + " ms"); sender.Join();
        watch.Restart(); surface.WaitForEvent(5000); Assert.True(watch.ElapsedMilliseconds < 100);  // pending event: no wait
        Assert.Equal(3, surface.Poll().Type);
        surface.Dispose(); watch.Restart(); surface.WaitForEvent(5000); Assert.True(watch.ElapsedMilliseconds < 100);
    }

    [Fact]
    public void ClipboardCopiesFromTheFocusedWindowAndPastesOncePerPasteKey()
    {
        var h = new Host(); using var g = new ProcessGraphics(h);
        int handle = g.Open(160, 100, "Aurora");
        var surface = h.Surfaces[0];
        SessionClipboard.Text = "before";
        Assert.Equal(-1, g.CopyText(handle, "hidden"));                // no keyboard, no copy
        Assert.Equal("before", SessionClipboard.Text);
        surface.Focused = true;
        Assert.Equal(-9, g.CopyText(handle + 1, "x"));
        Assert.Equal(0, g.CopyText(handle, "copied \u00e4"));
        Assert.Equal("copied \u00e4", SessionClipboard.Text);
        Assert.Null(g.PasteText(handle, out int error)); Assert.Equal(-1, error);   // nobody pressed Ctrl+V
        surface.KeyDelivered(true);
        Assert.Equal("copied \u00e4", System.Text.Encoding.UTF8.GetString(g.PasteText(handle, out error)!)); Assert.Equal(0, error);
        Assert.Null(g.PasteText(handle, out error)); Assert.Equal(-1, error);       // once per key
        surface.KeyDelivered(true); surface.KeyDelivered(false);                    // another key withdraws it
        Assert.Null(g.PasteText(handle, out error));
        surface.KeyDelivered(true); surface.Focused = false;                         // so does losing focus
        Assert.Null(g.PasteText(handle, out error));
        surface.Focused = true; SessionClipboard.Text = ""; surface.KeyDelivered(true);
        Assert.Null(g.PasteText(handle, out error)); Assert.Equal(-61, error);      // empty clipboard
    }

    [Fact]
    public void PhysicalEdgesRequireOptInAndPairOnlyWithinTheSameFocus()
    {
        using var surface = new ProcessSurface(160, 100, "keys");
        surface.Focused = true;
        surface.KeyEdges([0x11, 0x111]);
        Assert.Equal(0, surface.Poll().Type);
        Assert.Equal(0, surface.EnableKeyEdges());
        surface.KeyEdges([0x11, 0x111, 0x2a]);
        Assert.Equal(new ProcessGraphicsEvent(14, 0x11, 0, 0, 0, 0), surface.Poll());
        Assert.Equal(new ProcessGraphicsEvent(15, 0x11, 0, 0, 0, 0), surface.Poll());
        Assert.Equal(14, surface.Poll().Type);
        surface.Focused = false;
        Assert.Equal(7, surface.Poll().Type);
        surface.KeyEdges([0x11]);
        surface.Focused = true;
        surface.KeyEdges([0x111, 0x12a]);
        Assert.Equal(0, surface.Poll().Type);

        surface.KeyEdges([0x11]);
        for (int i = 0; i < 63; i++) { surface.Send(new(3, 'a', 0, 0, 0, 0)); }
        surface.KeyEdges([0x111]); // this edge itself would overflow the queue
        Assert.Equal(7, surface.Poll().Type);
        Assert.Equal(0, surface.Poll().Type);
        surface.KeyEdges([0x11, 0x111]);
        Assert.Equal(14, surface.Poll().Type);
        Assert.Equal(15, surface.Poll().Type);
    }
    [Fact]
    public void PointerMotionIsOptInCoalescedAndNeverDisplacesInput()
    {
        var h = new Host(); using var g = new ProcessGraphics(h);
        int handle = g.Open(160, 100, "M");
        Assert.Equal(-9, g.EnablePointerMotion(handle + 1));
        var surface = h.Surfaces[0];
        surface.SendPointerMove(1, 2);
        Assert.Equal(0, surface.Poll().Type);                         // legacy clients see nothing
        Assert.Equal(0, g.EnablePointerMotion(handle));
        surface.Send(new(3, 'a', 0, 0, 0, 0));
        for (int i = 0; i < 10000; i++) { surface.SendPointerMove(i % 160, i % 100); }
        Assert.Equal(3, surface.Poll().Type);                         // input first, never reset
        var move = surface.Poll();
        Assert.Equal(new ProcessGraphicsEvent(11, 0, 9999 % 160, 9999 % 100, 0, 0), move);
        Assert.Equal(0, surface.Poll().Type);                         // exactly one pending move
        surface.SendPointerLeave();
        Assert.Equal(new ProcessGraphicsEvent(11, 0, -1, -1, 0, 0), surface.Poll());
        surface.SendPointerMove(3, 3); surface.Dispose();
        Assert.Equal(1, surface.Poll().Type);                         // close stays sticky
        Assert.Equal(-9, g.EnablePointerMotion(handle + 1));
    }
    [Fact]
    public void OwnedHandlesNeverAliasOtherInvocationsOrClosedHandles()
    {
        var h = new Host(); using var a = new ProcessGraphics(h); using var b = new ProcessGraphics(h);
        int handle = a.Open(160, 100, "A");
        Assert.Equal(-9, b.Close(handle)); Assert.Equal(-24, a.Open(160, 100, "duplicate"));
        Assert.Equal(0, a.Close(handle)); Assert.Equal(-9, a.Size(handle));
        int next = a.Open(160, 100, "B"); Assert.NotEqual(handle, next);
        Assert.Equal(-9, a.Close(handle)); Assert.False(h.Surfaces[1].Ended);
    }
    [Fact]
    public void DisposalAndStickyCloseCannotBeOverwrittenByInputFlood()
    {
        var h = new Host(); var a = new ProcessGraphics(h); int n = a.Open(160, 100, "A");
        var s = h.Surfaces[0]; s.RequestClose();
        for (int i = 0; i < 1000; i++) { s.Send(new(3, i, 0, 0, 0, 0)); }
        Assert.Equal(1, a.Poll(n)!.Value.Type); Assert.Equal(-32, a.Present(n, new byte[64000]));
        a.Dispose(); a.Dispose(); Assert.Equal(-9, a.Size(n)); Assert.Equal(-9, a.Open(160, 100, "resurrection")); Assert.True(s.Ended);
    }
    [Fact]
    public void QueueOverflowSignalsResetAndRemainsBounded()
    {
        var s = new ProcessSurface(160, 100, "A");
        for (int i = 0; i < 65; i++) { s.Send(new(3, i, 0, 0, 0, 0)); }
        Assert.Equal(7, s.Poll().Type); Assert.Equal(64, s.Poll().Code); Assert.Equal(0, s.Poll().Type);
    }
    [Fact]
    public void FrameIsOwnedOpaqueAndFixedSize()
    {
        var s = new ProcessSurface(160, 100, "A"); byte[] source = new byte[s.Bytes];
        BinaryPrimitives.WriteUInt32LittleEndian(source, 0x00123456);
        Assert.Equal(-22, s.Present(new byte[4])); Assert.Equal(0, s.Present(source));
        Array.Clear(source); int[] frame = new int[16000];
        Assert.True(s.CopyFrame(frame, false)); Assert.Equal(unchecked((int)0xff123456), frame[0]);
        frame[0] = 0; Assert.True(s.CopyFrame(frame, true)); Assert.NotEqual(0, frame[0]);
        Assert.False(s.CopyFrame(frame, false)); s.Dispose(); Assert.False(s.CopyFrame(frame, true));
    }
    [Fact]
    public void InvalidDimensionsTitlesAndHeadlessDoNotCreateSurfaces()
    {
        var h = new Host(); using var a = new ProcessGraphics(h);
        foreach (var title in new[] { "", "a\nb", "\0", new string('x', 81) })
        { Assert.Equal(-22, a.Open(160, 100, title)); }
        Assert.Equal(-22, a.Open(int.MaxValue, 100, "bad")); Assert.Empty(h.Surfaces);
        using var none = new ProcessGraphics(null); Assert.Equal(-19, none.Open(160, 100, "headless"));
    }
    [Fact]
    public void OpenAndPresentationHaveIndependentFiniteBudgets()
    {
        var h = new Host(); using var a = new ProcessGraphics(h);
        for (int i = 0; i < 4; i++) { Assert.Equal(0, a.Close(a.Open(160, 100, "A"))); }
        Assert.Equal(-24, a.Open(160, 100, "A"));
    }
    [Fact]
    public void RenewPresentationQuotaRetainsOwnedHandleAndRevocation()
    {
        var host = new Host(); using var graphics = new ProcessGraphics(host);
        int handle = graphics.Open(160, 100, "interactive"); byte[] pixels = new byte[64000];
        for (int i = 0; i < ProcessGraphics.MaximumPresents; i++) { Assert.Equal(0, graphics.Present(handle, pixels)); }
        Assert.Equal(-27, graphics.Size(handle));
        var profile = new ProcessInteractive(); Assert.Equal(0, profile.Enable(graphics.OwnsLive(handle), 0));
        Assert.True(profile.Advance(graphics.Live, 60000, out bool renew)); Assert.True(renew);
        graphics.RenewBudget(); Assert.Equal(64000, graphics.Size(handle));
        Assert.Equal(0, graphics.Present(handle, pixels));
        host.Surfaces[0].Dispose(); Assert.False(graphics.Live);
        Assert.False(graphics.OwnsLive(handle));
        Assert.True(profile.Advance(graphics.Live, 60001, out renew)); Assert.False(renew);
        Assert.False(profile.Advance(graphics.Live, 62001, out renew)); Assert.False(renew);
        graphics.RenewBudget(); Assert.Equal(-32, graphics.Present(handle, pixels));
    }
    [Fact]
    public void RequestRejectsUnsupportedVersionFlagsSizesAndReservedFields()
    {
        byte[] b = new byte[48];
        BinaryPrimitives.WriteUInt32LittleEndian(b, 1); BinaryPrimitives.WriteUInt32LittleEndian(b.AsSpan(8), 640);
        BinaryPrimitives.WriteUInt32LittleEndian(b.AsSpan(12), 480); BinaryPrimitives.WriteUInt64LittleEndian(b.AsSpan(24), 80);
        Assert.True(ProcessGraphicsRequest.TryRead(b, out var r)); Assert.Equal(640, r.Width);
        foreach (int offset in new[] { 0, 4, 8, 12, 24, 32, 40 })
        {
            byte[] bad = (byte[])b.Clone(); bad[offset] = 255;
            Assert.False(ProcessGraphicsRequest.TryRead(bad, out _));
        }
        Assert.False(ProcessGraphicsRequest.TryRead(b.AsSpan(1), out _));
    }
    [Fact]
    public void EventWireHasFixedLayoutAndSignedCoordinates()
    {
        byte[] b = new ProcessGraphicsEvent(6, 1, -3, 100, 7, 2).Encode();
        Assert.Equal(24, b.Length); Assert.Equal(-3, BinaryPrimitives.ReadInt32LittleEndian(b.AsSpan(8)));
        Assert.Equal(7, BinaryPrimitives.ReadInt32LittleEndian(b.AsSpan(16)));
    }
    [Fact]
    public void ResizeRequiresOptInOwnedHandleAndExactCurrentAcknowledgement()
    {
        var host = new Host();using var g = new ProcessGraphics(host);int handle=g.Open(600,480,"resize",2);var surface=host.Surfaces[0];
        surface.RequestResize(1280,692);Assert.Equal(600,surface.Width);
        Assert.Equal(-9,g.EnableResize(handle+1));Assert.Equal(0,g.EnableResize(handle));
        surface.RequestResize(1280,692);var e=g.Poll(handle)!.Value;Assert.Equal(10,e.Type);Assert.Equal(1280,e.X);Assert.Equal(692,e.Y);
        var snapshot=g.Viewport(handle)!;var request=new byte[24];BinaryPrimitives.WriteUInt32LittleEndian(request,1);
        snapshot.AsSpan(8,16).CopyTo(request.AsSpan(8));
        surface.RequestResize(1000,600);Assert.Equal(-11,g.AcceptResize(handle,request));Assert.Equal(600,surface.Width);
        snapshot=g.Viewport(handle)!;snapshot.AsSpan(8,16).CopyTo(request.AsSpan(8));Assert.Equal(0,g.AcceptResize(handle,request));
        Assert.Equal((1000,600),surface.FrameSize);Assert.Equal(2400000,g.Size(handle));
        Assert.False(surface.CopyFrame(new int[1000*600],false));
        surface.RequestResize(int.MaxValue,int.MaxValue);Assert.Equal((1000,600),surface.FrameSize);
        request[4]=1;Assert.Equal(-22,g.AcceptResize(handle,request));g.Close(handle);Assert.Null(g.Viewport(handle));
    }
}
