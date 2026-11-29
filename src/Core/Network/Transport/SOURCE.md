# Local Cosmos 3.0.89 network and clock adaptations

`tools/PatcherFixup/Program.cs` adapts intermediate build copies from NuGet 3.0.89. It does not change the
NuGet cache, dependency version, or sibling Cosmos source checkout.

VMware testing exposed zero destination MACs in DHCP broadcasts. The released
OutgoingBuffer bypasses ARP for limited IPv4 broadcasts without setting their
Ethernet destination. The enqueue adaptation now sets MACAddress.Broadcast only
when DestinationIP.IsBroadcastAddress is true; unicast routing/ARP is unchanged.
Method signatures and broadcast accessor contracts are checked before injection.
The native network suite captures live and installed traffic and requires both
DHCP Discover and Request to use ff:ff:ff:ff:ff:ff with matching Ethernet/BOOTP source
MACs. Slirp previously accepted the invalid zero destination and hid the defect.

The E1000E driver also returns early when RAL0/RAH0 contain a MAC, without ensuring
RAH0 bit 31 (address valid) is set. All ReadMacAddress returns now activate that
exact-match filter while preserving address bits. The explicit x64 build target
adapts the copied HAL reference after RunPatcher and before CheckIlcCache: the SDK's
plug-filtered list excludes HAL.X64, and applying after cache hashing would leave
the old driver in the compiled ELF. No promiscuous receive mode is enabled.
`ip` reports the initial validity bit, NIC/RX interrupts, driver-delivered/accepted
frames and DHCP replies/rejections. IRQ instrumentation duplicates the already-read
cause register value without clearing it again or changing dispatch. The user's
VMware screenshot confirms the filter was already valid, with zero NIC interrupts
and zero frames; the filter flag does not explain that failure. The driver now
registers its receive drain as a delegate for the timer-driven kernel loop, which
masks interrupts through the restoring scheduler scope to serialize poll/IRQ ring
consumption. Explicit catch/dispose also restores the mask on native exceptions.
Both drains are bounded to 32 descriptors per call; polling does not clear ICR or
disable normal interrupts. The precise VMware interrupt-routing cause is pending.
The native DHCP replay fixture
uses the observed 172.16.43.0/24, TTL/TOS and option profile with valid checksums,
testing both unicast and broadcast Ethernet Offer/ACK delivery through E1000E,
plus deliberate PCI INTx disable and successful DHCP reacquisition by polling.

The released receive storage subtracts `_dataOffset` from `_dataLength` a second
time while appending. Reading a snapshot of `Socket.Available` concurrently with an
incoming segment makes a full intended read partial; the next append can lose data
or pass a negative count to Buffer.BlockCopy in the NIC callback. QEMU reproduced
an unhandled exception during a retry after the first successful streamed download.

The adaptation adds a managed `_zenithReceive` field, replaces `get_Data`,
`AppendToData` and `AdvanceDataOffset` with calls into `Zenith.Network`, and releases
the field at Dispose. Method parameter/return signatures and CLOSED enum value 10
are checked; changes fail the build rather than guessing another layout. The injected
assembly has no Cosmos dependency, so no initializer cycle/private UnsafeAccessor
binding is required. No private object offsets are assumed.

The TCP socket fast path reads the published byte count directly and copies just
the requested prefix from immutable chunks. This applies to the socket plug and
the executed `System.Net.Sockets.Socket.Available` body. Full-size incoming
segments get their own chunk. Small writes share chunks up to 4 KiB.

The pinned IPv4 transmit queue drained each batch in reverse. A 4 MiB HTTP
download in QEMU produced 2,759 backward ACKs amongst 3,047 pure ACKs from the
guest. The adapter visits pending entries oldest first and permits the original
number of visits per pass. Entries waiting on ARP continue to occupy their
positions and packets enqueued during a send wait for the next pass. The sender
still receives the existing receive-window update when the application drains data.

`BoundedTcpBuffer` uses immutable byte-array snapshots and compare/exchange. One
consumer can advance while NIC appends without losing unread bytes or invalidating
the span being copied. Pending data is capped at 128 KiB per connection. Overflow
retires data and sets the owning connection closed, so HTTP completion fails rather
than allocating without limit. Temporary snapshot copies are managed allocations;
this is not a whole-kernel memory budget. TCP connection table behavior remains upstream. Concurrent multiple readers of one socket are not supported.

Host tests cover partial reads, snapshots, overflow and concurrent ordered transfer.
The local network QEMU suite covers stream/retry/cancel/fault cleanup on the actual
NativeAOT bridge. Keep this narrow adaptation version-pinned and propose the storage
fix upstream separately; do not silently remove it on a package upgrade.


M3 completion adds a signature-checked ingress guard before NetworkStack.HandlePacket.
Only bounded standard Ethernet ARP and unfragmented IPv4 ICMP/UDP/TCP pass. Header,
payload and option lengths plus IPv4/ICMP checksums are checked before construction;
IPv6/VLAN/jumbo/fragment traffic is outside this client profile. UDP/TCP checksum
verification stays in Cosmos. DHCP delivery constructs the UDP envelope directly,
bypassing the legacy fixed-offset unchecked DHCP parser; Zenith's bounded DHCP codec
handles it afterward. Upstream DHCP clients are not used by Zenith.

TCP's unused Options list is no longer materialized: its loop incorrectly traverses
payload length and treats EOL padding as an allocation size. Header length/flags and
payload offsets remain unchanged. The protocol FSM did not consult Options; ingress
validates their shape. This does not add MSS/window-scale/timestamp negotiation.

UDP and ICMP queues are adapted to BoundedPacketQueue<T> (32 packets, drop newest).
Immutable snapshots and compare/exchange avoid IRQ lock deadlocks and concurrent
Queue<T> resize/dequeue corruption. The corresponding derived DNS/DHCP queue call
sites are rebound too; Zenith still uses its own codecs. ARP caches, the outgoing
queue, TCP connection tables and connection retirement are not globally
bounded by these adaptations. They need future Internet/server hardening.

DateTimePlug.GetCurrentTicks returns ClockCorrection.Adjust(rawTicks), so BCL
DateTime/DateTimeOffset and ext2 timestamps share NTP correction. Zero/uninitialized
RTC remains invalid for TLS. The correction does not persist or write RTC.

The post-patcher/wrapper have explicit cache invalidation: changing them removes
Cosmos's patch cache stamp before SetupPatcher. All imports are rebound again before
write to remove the patcher's redundant self-reference. A contract mismatch fails
rather than applying a guess. No dependency cache or sibling checkout is edited.

P3 kernel delivery exposed an additional Cosmos 3.0.89 TCP issue: ACK-only payload
is appended without acknowledging it, so a large ordinary HTTP response exhausts
the peer's receive window. The signature-checked build copy now routes all nonempty
ESTABLISHED payload through the existing acknowledge path. Its receive-range check keeps the original
contiguous rule for control packets. In ESTABLISHED, ordinary ACK or ACK+PSH
payloads can also enter the pinned sender-ACK validation when they have new
bytes inside the advertised window. Reassembly feeds those bytes to the usual
ACK path. A gap leaves RCV.NXT unchanged. Filling it delivers the contiguous
prefix, including any buffered bytes, and advances the cumulative ACK. Sequence
arithmetic wraps at 32 bits. A retransmission overlapping the left edge supplies
only its missing suffix; bytes already stored in the window take precedence.
An out-of-order FIN awaits retransmission. An in-order FIN delivers exactly
its payload and then enters the original FIN transition. RST and URG handling
remain in the pinned stack.

The per-connection reorder ring is allocated on the first gap. It holds at most
32,768 bytes plus a 4 KiB presence bitmap. In-order transfers use the existing
contiguous buffer directly. Queued ranges fit inside the advertised 32 KiB
sequence interval. They occupy part of that interval without moving its right
edge past the buffer budget. Socket reads still reopen the window and release
of the per-connection buffer retires its pending state. Aggregate rejection,
buffered-segment and recovered-byte counters are available through `ip` and
transfer profiles. Rejected non-RST traffic keeps its duplicate ACK while
aggregate counters replace its per-segment UART trace.

ACK and outgoing payload packets advertise Zenith's receive window. The two
SocketPlug.SendTcp constructor sites are checked explicitly in copied Plugs
before ILC cache evaluation. The advertised window shrinks with unread bytes
and reopens when the application drains them. The adapter checks the upstream
ACK flag and branch structure before replacing the established payload append.
Upstream source remains unchanged. Host policy tests and native real ELF-sized HTTP
transfers cover this adaptation; the network lab remains a regression gate.

Local transfer measurements exposed a sleep after every productive fetch read and
high-volume successful-packet serial tracing. Fetch now drains ready data immediately
and sleeps only when no data progressed. PatcherFixup removes only pinned informational
IPv4/TCP trace statements and per-packet string formatting from build copies, retaining errors and status counters;
repeat adaptation is byte-idempotent. Incoming data is stored in immutable 4 KiB
chunks, copying at most a partial tail on append, and flattening a stable read snapshot
on demand. Advance drops consumed references rather than copying the unread window.
Unread bytes remain capped at 128 KiB; chunk storage may retain at most an additional
4 KiB consumed prefix, plus a lazily cached snapshot of the unread bytes. There is no
new TCP window-scale negotiation, reassembly or global whole-kernel memory guarantee.

The pinned SocketPlug.ConnectTcp timeout now marks the failed state machine CLOSED
before throwing. Upstream CloseTcp has no SYN_SENT retirement branch; without this,
Close leaves timed-out registrations and local ports in the TCP table. The adapter
checks the failure literal, Tcp local, status setter/enum and throw shape and is
byte-idempotent. It changes build copies only. NetworkService retries this specific
connect error once using a fresh socket; it does not replay TLS or application writes.
This mitigates failed handshakes; the cause of the operator's intermittent VMware
handshake losses still needs real-path validation.


Outgoing TCP port candidate generation is adapted separately in the pinned
`Tcp.GetDynamicPort`: its fixed s_nextPort increment/wrap prefix becomes a call
to `TcpPortAllocation.Next`. Signature, original IL shape, 65535 wrap bound and
collision-table checks are verified before modifying a build copy. Branch/local
identity and active-port exclusion remain intact; a second adaptation is byte
idempotent and drift is refused. `NetworkService.ConnectCore` seeds the candidate
sequence once from four hardware entropy bytes before opening its first TCP socket;
missing entropy fails closed. An odd stride and random offset visit all 16K dynamic
ports before repeating. This is bounded collision avoidance, not a CSPRNG or proof
of the stale-flow generator in the operator's VMware path. Loopback QEMU acceptance
and actual VMware/proxy acceptance are separate observations.

The timed `Tcp.WaitStatus` used by outbound connect and close now yields the
socket owner with a scheduler sleep and checks a monotonic deadline. A guest
trace showed this path parked in a device one-shot wait while the kernel and
other threads continued ticking. The adapter verifies the original timer call
and status signature before changing the build copy.
