#pragma warning disable COSMOS0002 // Pin experimental ICMP packet seam to Cosmos 3.0.89; validate in QEMU.
#pragma warning disable COSMOS0001 // Pin restoring interrupt-mask scope for serialized E1000E polling.
using System;
using System.Diagnostics;
using System.IO;
using System.Net;
using System.Net.Sockets;
using System.Text;
using System.Threading;
using Cosmos.Kernel.HAL.Vfs;
using Cosmos.Kernel.System.Network;
using Cosmos.Kernel.System.Network.Config;
using Cosmos.Kernel.System.Network.IPv4;
using UdpClient = Cosmos.Kernel.System.Network.UDP.UdpClient;
using Cosmos.Kernel.System.Vfs;
using Zenith.Core.Configuration;
using Zenith.Core.Security;
using Zenith.Core.Storage;
using Zenith.Core.Time;
using Zenith.Core.Network.Transport;
using NetPoint = Cosmos.Kernel.System.Network.EndPoint;

namespace Zenith.Core.Network;

/// <summary>Single IPv4 uplink. Serializes operations across the framework's shared client tables.</summary>
internal static class NetworkService
{
    private static readonly object s_gate = new();
    private static bool s_busy;
    private static int s_webClients;
    private const int MaximumWebClients = 4;
    // Cosmos socket and DNS tables are shared. A browser releases this gate
    // between socket calls, including while a peer has no bytes available.
    private static readonly object s_clientIo = new();
    private static T SocketIo<T>(Func<T> operation)
    {
        Monitor.Enter(s_clientIo);
        try { T result = operation(); Monitor.Exit(s_clientIo); return result; }
        catch { Monitor.Exit(s_clientIo); throw; }
    }
    internal static int TryReceiveClient(Socket socket, byte[] buffer)
    {
        Monitor.Enter(s_clientIo);
        try
        {
            int available = socket.Available;
            int count = available > 0 ? socket.Receive(buffer, 0, Math.Min(available, buffer.Length), SocketFlags.None)
                : socket.Connected ? -1 : 0;
            Monitor.Exit(s_clientIo);
            return count;
        }
        catch { Monitor.Exit(s_clientIo); throw; }
    }
    internal static int SendClient(Socket socket, byte[] buffer, int length)
    {
        Monitor.Enter(s_clientIo);
        try
        {
            int count = socket.Send(buffer, 0, length, SocketFlags.None);
            Monitor.Exit(s_clientIo);
            return count;
        }
        catch { Monitor.Exit(s_clientIo); throw; }
    }

    private static bool s_invalidConfiguration;
    private static long s_renewAt, s_expiresAt;
    private static string s_state = "not initialized", s_time = "not synchronized (unauthenticated NTP)";
    private static string[] s_dns = Array.Empty<string>();
    public static NetworkConfiguration Configuration { get; private set; } = NetworkConfiguration.Default;
    // For NetworkCenter (Beacon, call 667).
    public static bool Online => s_state == "online";
    public static bool Disconnected { get; private set; }
    public static bool Busy { get { lock (s_gate) { return s_busy || s_webClients != 0; } } }
    public static bool LeaseValid => s_expiresAt != 0 && !Expired;
    public static bool ResolverOverride { get; private set; }
    public static string[] Resolvers => s_dns;
    public static string State => s_state;
    public static long LeaseSeconds => s_expiresAt == 0 ? -1 : Math.Max(0, (s_expiresAt - Stopwatch.GetTimestamp()) / Stopwatch.Frequency);
    public static long RenewSeconds => s_renewAt == 0 || s_expiresAt == 0 ? -1 : Math.Max(0, (s_renewAt - Stopwatch.GetTimestamp()) / Stopwatch.Frequency);
    public static string Hostname { get; private set; } = "zenith";
    private static NetworkAdapter Adapter => NetworkManager.Primary;
    public static void Initialize()
    {
        try
        {
            Hostname = NetworkText.Host((BoundedFile.ReadText("/etc/hostname", 256) ?? "zenith").Trim());
            DnsConfig.HostName = Hostname;
            Configuration = NetworkConfiguration.Parse(BoundedFile.ReadText(NetworkConfiguration.Path, 4096) ?? Configuration.Serialize());
            // Check local files before enabling traffic; preserve invalid/future configuration.
            NetworkText.Resolvers(BoundedFile.ReadText("/etc/resolv.conf", 16384) ?? "");
            NetworkText.LookupHosts(BoundedFile.ReadText("/etc/hosts", 16384) ?? "", "localhost");
        }
        catch (Exception e) { s_invalidConfiguration = true; s_state = "configuration rejected: " + e.Message; Log.Write("network", s_state); NetworkCenter.Start(); return; }
        NetworkCenter.Start();
        StartBackground();
    }
    private static void StartBackground()
    {
        lock (s_gate) { if (s_busy || s_webClients != 0) { return; } s_busy = true; }
        new Thread(() =>
        {
            using var credentials = CredentialContext.Enter(Credentials.Root);
            try
            {
                ApplyCore(() => { });
                if (Configuration.Ntp.Length > 0 && Adapter.IPConfig is not null) { SynchronizeCore(Configuration.Ntp, Configuration.NtpPort, () => { }); }
            }
            catch (Exception e) { Log.Write("network", "boot/renewal: " + e.Message); }
            finally { lock (s_gate) { s_busy = false; } }
        }).Start();
    }
    // Receivers wait here instead of a fixed sleep: the kernel loop pulses after it sees new frames
    // (IRQ or polled) and hands the CPU over, so a reader resumes as soon as data arrives; a missed
    // pulse costs one bounded timeout.
    private static readonly object s_data = new();
    private static int s_seenFrames;
    public static bool WaitForData(int milliseconds)
    {
        // Unconditional: returning early on unseen frames could spin a receiver while the kernel
        // loop that counts them (the scheduler's idle thread) never gets to run.
        lock (s_data) { return Monitor.Wait(s_data, milliseconds); }
    }
    public static void Tick()
    {
        // Cosmos exposes a restoring scope. Dispose explicitly on failure too:
        // NativeAOT 3.0.89 does not reliably execute unwind-finally handlers.
        var interrupts = Cosmos.Kernel.Core.Scheduler.SchedulerManager.MaskInterrupts();
        try
        {
            var observer = TransferProfile.PollObserver;
            long started = observer?.Mark() ?? 0;
            int polled = E1000ReceiveFilter.Poll();
            observer?.AddPoll(started, polled);
            interrupts.Dispose();
        }
        catch { interrupts.Dispose(); throw; }
        int frames = Zenith.Core.Network.Transport.EthernetIngress.Received;
        if (frames != Volatile.Read(ref s_seenFrames)) { lock (s_data) { Volatile.Write(ref s_seenFrames, frames); Monitor.PulseAll(s_data); } Zenith.Core.Processes.WakeSignal.Request(); }
        NetworkCenter.Tick();
        if (!s_invalidConfiguration && !Disconnected && Configuration.Mode == "dhcp" && s_renewAt != 0 && Stopwatch.GetTimestamp() >= s_renewAt)
        { StartBackground(); }
    }
    private sealed class Operation : IDisposable
    {
        private readonly bool _web;
        public Operation(bool web) => _web = web;
        public void Dispose() { lock (s_gate) { if (_web) { s_webClients--; } else { s_busy = false; } } }
    }
    private static Operation Enter(bool parallelWeb = false)
    {
        bool busy;
        lock (s_gate)
        {
            busy = s_busy || (parallelWeb ? s_webClients >= MaximumWebClients : s_webClients != 0);
            if (!busy) { if (parallelWeb) { s_webClients++; } else { s_busy = true; } }
        }
        if (busy && parallelWeb) { throw new Zenith.Core.Processes.WebConnectionBusyException(); }
        if (busy) { throw new IOException("network busy; retry after the current operation finishes"); }
        return new Operation(parallelWeb);
    }
    // Cosmos 3.0.89 skips unwind-finally handlers. Catch in the owning frame before
    // rethrowing so failed/cancelled operations release registrations and handles too.
    private static T Run<T>(Func<T> body)
    {
        var operation = Enter();
        try { T result = body(); operation.Dispose(); return result; }
        catch { operation.Dispose(); throw; }
    }
    private static void Run(Action body) => Run(() => { body(); return 0; });
    private static void Close(Socket? socket) { try { socket?.Close(0); } catch { } }
    private static void Cleanup(string path) { try { if (File.Exists(path)) { File.Delete(path); } } catch { Log.Write("network", "staging cleanup failed: " + path); } }
    private static byte[] Random(int count)
    {
        byte[] bytes = new byte[count];
        if (!HardwareEntropy.Source.TryFill(bytes)) { throw new IOException("network requires hardware entropy; no predictable fallback"); }
        return bytes;
    }
    private static bool Expired => s_expiresAt != 0 && Stopwatch.GetTimestamp() >= s_expiresAt;
    private static void Ready()
    {
        var adapter = Adapter;
        if (!adapter.IsValid) { throw new IOException("no supported network adapter"); }
        if (!adapter.Ready || !adapter.LinkUp) { throw new IOException("network link is down"); }
        var config = adapter.IPConfig;
        if (config is null || config.Address.IsZero || Expired)
        { throw new IOException("no usable address; run netcfg apply (root)"); }
    }
    private static int s_dhcpReplies, s_dhcpRejected;
    private static string s_dhcpRejection = "none";
    public static string Status()
    {
        var b = new StringBuilder(); b.Append("hostname=" + Hostname + " mode=" + Configuration.Mode + " state=" + s_state + "\n");
        lock (s_gate) { b.Append("operation=" + (s_busy || s_webClients != 0 ? "busy" : "idle") + "\n"); }
        for (int i = 0; i < NetworkManager.DeviceCount; i++)
        {
            var a = NetworkManager.GetAdapter(i); var ip = a.IPConfig;
            b.Append("eth" + i + " " + a.Name + " mac=" + a.MacAddress + " link=" + (a.LinkUp ? "up" : "down") + " ready=" + a.Ready + "\n");
            b.Append("  address=" + (ip?.Address.ToString() ?? "none") + " mask=" + (ip?.SubnetMask.ToString() ?? "none")
                + " gateway=" + (ip?.DefaultGateway.ToString() ?? "none") + "\n");
        }
        b.Append("dns=" + string.Join(",", s_dns) + " lease=" + (Expired ? "expired" : s_expiresAt == 0 ? "none/static" : "valid") + "\n");
        b.Append("rx-frames=" + EthernetIngress.Received + " accepted=" + EthernetIngress.Accepted + "\n");
        if (E1000ReceiveFilter.Observed)
        {
            b.Append("receive-filter-initially-valid=" + E1000ReceiveFilter.InitiallyValid.ToString().ToLowerInvariant() + "\n");
            b.Append("nic-irqs=" + E1000ReceiveFilter.Interrupts + " rx-irqs=" + E1000ReceiveFilter.ReceiveInterrupts + "\n");
            b.Append("rx-polls=" + E1000ReceiveFilter.Polls + " polled-frames=" + E1000ReceiveFilter.PolledFrames + "\n");
        }
        b.Append("dhcp-replies=" + s_dhcpReplies + " rejected=" + s_dhcpRejected + " last-rejection=" + s_dhcpRejection + "\n");
        b.Append(TcpSegmentPolicy.Counters().Fields() + "\n");
        b.Append("time=" + s_time + "\n"); return b.ToString();
    }
    public static void Apply(Action cancel)
    {
        GuardedFilesystem.RequireRoot(); Run(() =>
        {
            // Validate every file before changing the active service or address.
            cancel();
            var next = NetworkConfiguration.Parse(BoundedFile.ReadText(NetworkConfiguration.Path, 4096) ?? Configuration.Serialize());
            string hostname = NetworkText.Host((BoundedFile.ReadText("/etc/hostname", 256) ?? Hostname).Trim());
            NetworkText.Resolvers(BoundedFile.ReadText("/etc/resolv.conf", 16384) ?? "");
            NetworkText.LookupHosts(BoundedFile.ReadText("/etc/hosts", 16384) ?? "", "localhost");
            Configuration = next; Hostname = hostname; DnsConfig.HostName = hostname;
            s_invalidConfiguration = false; Disconnected = false; ApplyCore(cancel);
        });
    }
    public static void SaveResolvers(string[] servers, Action cancel)
    {
        GuardedFilesystem.RequireRoot(); Run(() =>
        {
            cancel();
            var next = NetworkConfiguration.Parse(BoundedFile.ReadText(NetworkConfiguration.Path, 4096) ?? Configuration.Serialize());
            string text = "";
            foreach (string server in servers) { text += "nameserver " + NetworkText.Format(NetworkText.Ip(server)) + "\n"; }
            NetworkText.Resolvers(text);
            new NativeSettingsStore().Replace("/etc/resolv.conf", text);
            Configuration = next; s_invalidConfiguration = false; ApplyCore(cancel);
        });
    }
    public static void Save(NetworkConfiguration configuration, Action cancel)
    {
        GuardedFilesystem.RequireRoot(); Run(() => { cancel(); configuration.Validate();
        new NativeSettingsStore().Replace(NetworkConfiguration.Path, configuration.Serialize());
        Configuration = configuration; s_invalidConfiguration = false; Disconnected = false; ApplyCore(cancel); });
    }
    /// <summary>Disconnects until Connect or the next start, without changing the saved settings (Beacon's Disconnect).</summary>
    public static void Disconnect()
    {
        GuardedFilesystem.RequireRoot();
        Run(() => { Clear(); s_renewAt = 0; Disconnected = true; s_state = "disconnected"; });
        NetworkCenter.Offline(NetworkEventKind.Disconnected, "Disconnected");
    }
    private static void Clear()
    {
        NetworkStack.RemoveAllConfigIP(); s_dns = Array.Empty<string>(); s_expiresAt = 0;
        foreach (var server in new System.Collections.Generic.List<Address>(DnsConfig.Nameservers)) { DnsConfig.Remove(server); }
    }
    private static void ApplyCore(Action cancel)
    {
        s_state = "configuring"; s_renewAt = 0; Clear(); UdpClient? dhcp = null;
        try
        {
            cancel();
            if (Configuration.Mode == "off") { s_state = "disabled"; NetworkCenter.Offline(NetworkEventKind.TurnedOff, "Network turned off"); return; }
            if (!Adapter.IsValid || !Adapter.Ready || !Adapter.LinkUp) { throw new IOException("no ready adapter/link"); }
            if (Configuration.Mode == "static")
            {
                Configure(Configuration.Address, Configuration.Mask, Configuration.Gateway);
                if (Configuration.Dns != "0.0.0.0") { s_dns = new[] { Configuration.Dns }; }
            }
            else
            {
                s_dhcpReplies = 0; s_dhcpRejected = 0; s_dhcpRejection = "none";
                Configure("0.0.0.0", "0.0.0.0", "0.0.0.0");
                byte[] mac = new byte[6]; string[] segments = Adapter.MacAddress!.ToString().Split(':');
                for (int i = 0; i < 6; i++) { mac[i] = Convert.ToByte(segments[i], 16); }
                uint id = NetworkWire.U32(Random(4), 0);
                using var client = new UdpClient(68); dhcp = client; client.Connect(Address4.Broadcast, 67);
                DhcpLease? offer = null;
                for (int phase = 0; phase < 2; phase++)
                {
                    byte[] request = DhcpWire.Request(id, mac, offer); bool received = false;
                    for (int attempt = 0; attempt < 2 && !received; attempt++)
                    {
                        cancel(); client.Send(request); var timer = Stopwatch.StartNew();
                        while (timer.ElapsedMilliseconds < 2000)
                        {
                            cancel(); if (!Adapter.LinkUp) { throw new IOException("link disconnected during DHCP"); }
                            var source = new NetPoint(Address4.Zero, 0); byte[]? reply = client.Receive(ref source, 0);
                            if (reply is null) { Thread.Sleep(10); continue; }
                            s_dhcpReplies++;
                            if (source.Port != 67) { s_dhcpRejected++; s_dhcpRejection = "unexpected source port"; continue; }
                            try
                            {
                                var lease = DhcpWire.Parse(reply, id, mac, phase == 0 ? (byte)2 : (byte)5);
                                if (phase == 1 && (lease.Address != offer!.Address || lease.Server != offer.Server))
                                { s_dhcpRejected++; s_dhcpRejection = "ACK does not match selected offer"; continue; }
                                offer = lease; received = true; break;
                            }
                            catch (Exception e)
                            { if (e is not IOException) { throw; } s_dhcpRejected++; s_dhcpRejection = e.Message; }
                        }
                    }
                    if (!received) { throw new IOException("DHCP timed out; no accepted " + (phase == 0 ? "offer" : "ACK")); }
                }
                Configure(NetworkText.Format(offer!.Address), NetworkText.Format(offer.Mask), NetworkText.Format(offer.Gateway));
                if (offer.Dns != 0) { s_dns = new[] { NetworkText.Format(offer.Dns) }; }
                long duration = Math.Min((long)offer.Seconds, 86400) * Stopwatch.Frequency;
                s_expiresAt = Stopwatch.GetTimestamp() + duration; s_renewAt = Stopwatch.GetTimestamp() + duration / 2;
            }
            string[] overrides = NetworkText.Resolvers(BoundedFile.ReadText("/etc/resolv.conf", 16384) ?? "");
            ResolverOverride = overrides.Length > 0;
            if (overrides.Length > 0) { s_dns = overrides; }
            foreach (string dns in s_dns) { DnsConfig.Add(new Address4(NetworkText.Ip(dns))); }
            s_state = "online"; Log.Write("network", "online address=" + Adapter.IPConfig!.Address + " dns=" + string.Join(",", s_dns));
            NetworkCenter.Online(Adapter.IPConfig!.Address.ToString(), Configuration.Mode == "dhcp");
        }
        catch (Exception e)
        {
            dhcp?.Dispose(); Clear(); s_state = "offline (configuration failed/cancelled)";
            if (e is not OperationCanceledException)
                NetworkCenter.Offline(NetworkEventKind.Failed, Configuration.Mode == "dhcp" ? "Could not connect: no DHCP answer" : "Could not connect: " + e.Message);
            if (Configuration.Mode == "dhcp") { s_renewAt = Stopwatch.GetTimestamp() + 30 * Stopwatch.Frequency; }
            throw;
        }
    }
    private static void Configure(string address, string mask, string gateway)
    {
        NetworkStack.RemoveAllConfigIP();
        if (!IPConfig.Enable(Adapter, new Address4(NetworkText.Ip(address)), new Address4(NetworkText.Ip(mask)), new Address4(NetworkText.Ip(gateway))))
        { throw new IOException("adapter refused IPv4 configuration"); }
    }
    private static byte[] Exchange(byte[] request, string address, int port, Action cancel, Func<byte[], bool> accept)
    {
        Ready(); int local = UdpClient.GetDynamicPort(); if (local == 0) { throw new IOException("no free UDP port"); }
        using var client = new UdpClient(local);
        try
        { client.Connect(new Address4(NetworkText.Ip(address)), port);
        for (int attempt = 0; attempt < 2; attempt++)
        {
            cancel(); client.Send(request); var timer = Stopwatch.StartNew();
            while (timer.ElapsedMilliseconds < 2000)
            {
                cancel(); Ready(); var source = new NetPoint(Address4.Zero, 0); byte[]? reply = client.Receive(ref source, 0);
                if (reply is null) { Thread.Sleep(10); continue; }
                if (source.Port == port && source.Address.ToString() == NetworkText.Format(NetworkText.Ip(address)) && accept(reply)) { return reply; }
            }
        }
        throw new IOException("UDP request timed out (server, route or firewall)");
        } catch { client.Dispose(); throw; }
    }
    private static string? LocalAddress(string host, bool useHosts)
    {
        try { return NetworkText.Format(NetworkText.Ip(host)); } catch (Exception e) { if (e is not IOException) { throw; } }
        return useHosts ? NetworkText.LookupHosts(BoundedFile.ReadText("/etc/hosts", 16384) ?? "", NetworkText.Host(host)) : null;
    }
    // Snapshot just the selected hosts entry and optional trust material before
    // releasing the native file service for the duration of DNS/TCP/TLS.
    internal sealed record WebClientFiles(string? LocalAddress, string? Trust)
    {
        public static WebClientFiles Read(string host, bool secure) =>
            new(NetworkService.LocalAddress(host, true), secure ? BoundedFile.ReadText(TlsConnection.TrustPath, 4096) : null);
    }
    private static string ResolveCore(string host, Action cancel, string? server = null, int port = 53, WebClientFiles? files = null)
    {
        cancel();
        string? local = files is null ? LocalAddress(host, server is null) : files.LocalAddress;
        if (local is not null) { return local; }
        host = NetworkText.Host(host);
        Ready(); string[] servers = server is null ? s_dns : new[] { server };
        if (servers.Length == 0) { throw new IOException("no DNS servers; configure resolv.conf or DHCP"); }
        ushort id = NetworkWire.U16(Random(2), 0); byte[] query = DnsWire.Query(host, id); string answer = "";
        foreach (string dns in servers)
        {
            try
            {
                Exchange(query, dns, port, cancel, reply =>
                { try { answer = DnsWire.Parse(reply, host, id); return true; } catch (Exception e) { if (e is not IOException) { throw; } return false; } });
                return answer;
            }
            catch (Exception e) { if (e is not IOException) { throw; } }
        }
        throw new IOException("DNS resolution failed: timeout or rejected reply");
    }
    public static string Resolve(string host, Action cancel, string? server = null, int port = 53)
    {
        var timer = Stopwatch.StartNew();
        string result = Run(() => ResolveCore(host, cancel, server, port));
        if (server is null) { NetworkCenter.DnsTime(timer.ElapsedMilliseconds); }
        return result;
    }
    public static long Ping(string host, Action cancel)
    {
        return Run(() => { string ip = ResolveCore(host, cancel); Ready();
        using var client = new IcmpClient();
        try { client.Connect(new Address4(NetworkText.Ip(ip)));
        ushort id = NetworkWire.U16(Random(2), 0); var timer = Stopwatch.StartNew(); client.SendEcho(id, 1);
        while (timer.ElapsedMilliseconds < 3000)
        {
            cancel(); Ready(); var packet = client.ReceivePacket(0);
            if (packet is not null && packet.IcmpType == 0 && packet.SourceIP.ToString() == ip)
            { var echo = new IcmpEchoReply(packet.RawData); if (echo.IcmpId == id && echo.IcmpSequence == 1) { return timer.ElapsedMilliseconds; } }
            Thread.Sleep(10);
        }
        throw new IOException("ICMP echo timed out (destination may reject ping)");
        } catch { client.Dispose(); throw; } });
    }
    public static void Synchronize(string host, int port, Action cancel)
    { GuardedFilesystem.RequireRoot(); Run(() => SynchronizeCore(host, port, cancel)); }
    private static void SynchronizeCore(string host, int port, Action cancel)
    {
        byte[] nonce = Random(8); DateTime time = default; var timer = Stopwatch.StartNew();
        Exchange(NtpWire.Request(nonce), ResolveCore(host, cancel), port, cancel, reply =>
        { try { time = NtpWire.Parse(reply, nonce); return true; } catch (Exception e) { if (e is not IOException) { throw; } return false; } });
        cancel(); SystemClock.Synchronize(time); SystemClock.Source = "NTP " + host + " (unauthenticated)"; s_time = "synchronized via " + host + " (unauthenticated; RTT=" + timer.ElapsedMilliseconds + "ms)";
        Log.Write("network", s_time);
    }
    private static Socket ConnectCore(string host, int port, Action cancel, WebClientFiles? files = null)
    {
        string ip = ResolveCore(host, cancel, files: files); Ready(); cancel();
        if (!TcpPortAllocation.Initialized)
        { TcpPortAllocation.Initialize(NetworkWire.U32(Random(4), 0)); }
        return TcpConnector.Connect(
            () => new Socket(System.Net.Sockets.AddressFamily.InterNetwork, SocketType.Stream, ProtocolType.Tcp),
            socket => socket.Connect(new IPAddress(new Address4(NetworkText.Ip(ip)).ToBytes()), port),
            Close, cancel, () => Thread.Sleep(250),
            text => Log.Write("network", text), host + ":" + port + " (" + ip + ")");
    }
    // A legacy operation owns the uplink exclusively. Browser transports share four
    // slots with each other while configuration and trusted operations remain exclusive.
    internal static Zenith.Core.Processes.IProcessConnection OpenClient(string host, int port, bool secure, Action cancel, bool webTrust = false, WebClientFiles? files = null)
    {
        bool parallelWeb = files is not null;
        var operation = Enter(parallelWeb); Socket? socket = null; TlsConnection? tls = null;
        try
        {
            socket = SocketIo(() => ConnectCore(host, port, cancel, files));
            if (secure)
            {
                tls = new TlsConnection(socket, host, cancel, Ready, webTrust, files);
            }
            return new ClientConnection(socket, tls, operation, cancel, parallelWeb);
        }
        catch { tls?.Dispose(); SocketIo(() => { Close(socket); return 0; }); operation.Dispose(); throw; }
    }
    private sealed class ClientConnection : Zenith.Core.Processes.IProcessConnection
    {
        private readonly Socket _socket;
        private readonly TlsConnection? _tls;
        private readonly Operation _operation;
        private readonly Action _cancel;
        private readonly Stopwatch _timer = Stopwatch.StartNew();
        private bool _closed;
        private readonly bool _parallelWeb;
        private long _waitingSince = -1;
        public ClientConnection(Socket socket, TlsConnection? tls, Operation operation, Action cancel, bool parallelWeb)
        { _parallelWeb = parallelWeb; _socket = socket; _tls = tls; _operation = operation; _cancel = cancel; }
        private void Check()
        {
            _cancel(); Ready();
            if (_closed) { throw new IOException("native transport is closed"); }
            if (_timer.ElapsedMilliseconds > 900000) { throw new IOException("native transport lifetime exceeded 900s"); }
        }
        public int Read(byte[] buffer)
        {
            Check(); if (buffer.Length == 0) { return 0; }
            if (_parallelWeb)
            {
                int count = _tls == null ? TryReceiveClient(_socket, buffer) : _tls.TryRead(buffer);
                if (count >= 0) { _waitingSince = -1; return count; }
                long now = _timer.ElapsedMilliseconds;
                if (_waitingSince < 0) { _waitingSince = now; }
                if (now - _waitingSince >= 30000) { throw new IOException("browser transport read timed out after 30s"); }
                return -11;
            }
            if (_tls is not null) { return _tls.Read(buffer, 30000); }
            var idle = Stopwatch.StartNew();
            while (true)
            {
                Check(); int count = TryReceiveClient(_socket, buffer);
                if (count >= 0) { return count; }
                if (idle.ElapsedMilliseconds > 30000) { throw new IOException("native TCP read timed out after 30s"); }
                WaitForData(10);
            }
        }
        public int Write(byte[] buffer)
        { Check(); if (_tls is not null) { _tls.Write(buffer); return buffer.Length; } return SendClient(_socket, buffer, buffer.Length); }
        public void Dispose()
        {
            if (_closed) { return; } _closed = true;
            try { _tls?.Dispose(); } catch { }
            SocketIo(() => { Close(_socket); return 0; }); _operation.Dispose();
        }
    }
    public static void Probe(string host, int port, Action cancel)
    { Run(() => { Socket socket = ConnectCore(host, port, cancel); Close(socket); }); }
    public static void TlsSelfTest() => Run(() =>
    {
        TlsConnection.SelfTest();
        // Exercise the patched ingress entry, not just the host-tested validator.
        NetworkStack.HandlePacket(new byte[1], 14);
        NetworkStack.HandlePacket(new byte[42], 1515);
        byte[] broken = new byte[42]; broken[12] = 8; broken[14] = 0x45;
        broken[16] = 255; broken[17] = 255;
        NetworkStack.HandlePacket(broken, broken.Length);
    });
    public static void Trust(string path, string fingerprint, Action cancel)
    {
        GuardedFilesystem.RequireRoot(); Run(() =>
        {
            cancel(); string ca = BoundedFile.ReadText(path, 4096) ?? throw new IOException("trust source does not exist");
            foreach (char c in ca) { if (c > 127 || c == 0) { throw new IOException("trust bundle must be ASCII PEM"); } }
            if (fingerprint.Length != 64) { throw new IOException("expected SHA256 of the exact PEM file (64 hex digits)"); }
            byte[] hash = new byte[32]; Sha256.Hash(Encoding.ASCII.GetBytes(ca), hash);
            if (!Convert.ToHexString(hash).Equals(fingerprint, StringComparison.OrdinalIgnoreCase))
            { throw new IOException("trust bundle SHA256 mismatch; existing trust preserved"); }
            TlsConnection.ValidateTrust(ca); cancel();
            new NativeSettingsStore().Replace(TlsConnection.TrustPath, ca);
        });
    }
    public static void TrustFromUrl(string url, string fingerprint, Action cancel, Action<string> report)
    {
        GuardedFilesystem.RequireRoot();
        if (fingerprint.Length != 64 || !System.Linq.Enumerable.All(fingerprint, c =>
            c is >= '0' and <= '9' or >= 'a' and <= 'f' or >= 'A' and <= 'F'))
        { throw new IOException("expected SHA256 of the exact PEM file (64 hex digits)"); }
        string temporary = "/tmp/tls-bootstrap-" + Convert.ToHexString(Random(8)) + ".pem";
        try
        {
            Fetch(url, temporary, false, cancel, report, 4096);
            Trust(temporary, fingerprint, cancel);
            File.Delete(temporary);
        }
        catch
        {
            try { if (File.Exists(temporary)) { File.Delete(temporary); } } catch { }
            throw;
        }
    }
    public static int Fetch(string url, string destination, bool replace, Action cancel, Action<string> report, int maximum = HttpDownload.DefaultMaximumBytes, bool webTrust = false, Action<string>? timing = null)
    {
        return Run(() => { var target = HttpTarget.Parse(url); var metadata = new VfsFileMetadata();
        if (metadata.TryRead(destination, out var existing) && (!replace || existing.Type != "regular file"))
        { throw new IOException("destination exists; --replace permits regular files only"); }
        string temporary = destination + ".fetch-" + Convert.ToHexString(Random(8));
        try
        {
            for (int attempt = 0; attempt < 2; attempt++)
            {
                cancel(); Socket? socket = null; TlsConnection? tls = null; IVfsFileHandle? staged = null; bool retry = false;
                var profile = timing is null ? null : new TransferProfile();
                try
                {
                    if (File.Exists(temporary)) { File.Delete(temporary); }
                    if (!VfsManager.TryCreateFile(temporary, (VfsMode)0x180) || !VfsManager.TryOpenFile(temporary, out var file))
                    { throw new IOException("cannot stage download beside destination"); }
                    staged = file; int received;
                    long setupStart = profile?.Mark() ?? 0;
                    long commitStart;
                    using (file)
                    {
                        var decoder = new HttpDownload((bytes, offset, count) =>
                        {
                            long started = profile?.Mark() ?? 0;
                            if (file.Write(bytes.AsSpan(offset, count)) != count) { throw new IOException("download write failed"); }
                            if (profile is not null) { profile.WriteTicks += TransferProfile.Since(started); }
                        }, cancel, maximum, bytes => DownloadSpace.Check(file, bytes));
                        socket = ConnectCore(target.Host, target.Port, cancel);
                        byte[] request = target.Request;
                        if (target.Secure)
                        {
                            tls = new TlsConnection(socket, target.Host, cancel, Ready, webTrust); tls.Write(request);
                        }
                        else if (socket.Send(request, 0, request.Length, SocketFlags.None) != request.Length) { throw new IOException("short HTTP request write"); }
                        if (profile is not null) { profile.SetupTicks = TransferProfile.Since(setupStart); profile.ObservePolls(); }
                        var total = Stopwatch.StartNew(); var idle = Stopwatch.StartNew(); int nextProgress = 65536;
                        // Reuse bounded read storage throughout the transfer instead
                        // of allocating another bulk array for every socket read.
                        byte[] data = new byte[tls is null ? 131072 : 16384];
                        while (!decoder.Done)
                        {
                            cancel(); Ready(); int available = tls is null ? socket.Available : 0; bool progressed = false;
                            if (tls is not null)
                            {
                                int remaining = HttpDownload.TransferMilliseconds(maximum) - (int)total.ElapsedMilliseconds;
                                if (remaining <= 0) { HttpDownload.CheckTimeout(idle.ElapsedMilliseconds, total.ElapsedMilliseconds + 1, decoder.Received, decoder.Length, maximum); }
                                int count = tls.Read(data, Math.Max(1, Math.Min(HttpDownload.IdleMilliseconds(maximum), remaining)), profile);
                                if (count > 0) { decoder.Feed(data, count); idle.Restart(); progressed = true; }
                                else { decoder.Complete(); }
                                if (decoder.Received >= nextProgress) { report("fetch progress " + decoder.Received + "/" + decoder.Length); nextProgress = decoder.Received + 65536; }
                            }
                            else if (available > 0)
                            {
                                // Transport adaptation caps pending data and preserves snapshots across IRQ appends.
                                // Drain currently available data; file size never determines receive allocation.
                                if (available > 131072) { throw new IOException("TCP receive staging exceeds 128 KiB"); }
                                long receiveStart = profile?.Mark() ?? 0;
                                int count = socket.Receive(data, 0, available, SocketFlags.None);
                                profile?.AddReceive(receiveStart);
                                if (count > 0) { decoder.Feed(data, count); idle.Restart(); progressed = true; }
                                if (decoder.Received >= nextProgress) { report("fetch progress " + decoder.Received + "/" + decoder.Length); nextProgress = decoder.Received + 65536; }
                            }
                            else if (!socket.Connected) { decoder.Complete(); }
                            HttpDownload.CheckTimeout(idle.ElapsedMilliseconds, total.ElapsedMilliseconds, decoder.Received, decoder.Length, maximum);
                            // Drain queued bytes immediately. Sleeping after each productive
                            // read throttles local transfers to one small window per tick.
                            if (!decoder.Done && !progressed)
                            {
                                long waitStart = profile?.Mark() ?? 0;
                                bool signalled = WaitForData(10);
                                profile?.AddWait(waitStart, signalled);
                            }
                        }
                        profile?.StopObserving();
                        decoder.Complete(); report("fetch progress " + decoder.Received + "/" + decoder.Length); cancel();
                        commitStart = profile?.Mark() ?? 0;
                        if (!file.TryFlush()) { throw new IOException("download flush failed"); } received = decoder.Received;
                    }
                    cancel();
                    if (metadata.TryRead(destination, out existing) && (!replace || existing.Type != "regular file")) { throw new IOException("destination changed during download"); }
                    if (!VfsManager.TryRename(temporary, destination)) { throw new IOException("download commit failed"); }
                    SystemMounts.SyncAll();
                    if (profile is not null)
                    {
                        profile.CommitTicks = TransferProfile.Since(commitStart);
                        timing!(profile.Summary(received, attempt + 1));
                    }
                    return received;
                }
                // Use one catch-all: the released runtime does not reliably select typed catches.
                // Do not invoke cancellation/output callbacks from inside its catch funclet.
                catch (Exception e)
                {
                    profile?.StopObserving(); staged?.Dispose(); tls?.Dispose(); Close(socket);
                    if (!HttpDownload.RetryGet(e, attempt)) { throw; }
                    retry = true;
                }
                finally { tls?.Dispose(); Close(socket); }
                if (retry) { cancel(); report("fetch retry 2/2"); }
            }
            throw new IOException("HTTP download failed");
        }
        catch { Cleanup(temporary); throw; }
        finally { Cleanup(temporary); } });
    }
}
