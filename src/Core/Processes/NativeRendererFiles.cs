using System;
using System.Collections.Generic;
using System.IO;
using Zenith.Core.Packages;
using Zenith.Core.Security;

namespace Zenith.Core.Processes;

/// <summary>The renderer sees immutable copies of its signed data and the one
/// document its coordinator explicitly granted. No ambient filesystem access.</summary>
internal sealed class NativeRendererFiles(ProcessRenderer channel, PackageManifest manifest, string program)
    : IProcessFiles, IProcessLinkMetadata
{
    private readonly Dictionary<string, RendererDocument> _assets = new(StringComparer.Ordinal);
    private readonly string _assetRoot = "/usr/share/zenith/" + program + "/";

    internal static RendererDocument Capture(string path)
    {
        var source = new NativeProcessFiles();
        var info = source.Stat(path);
        if ((info.Mode & 0xf000) != 0x8000 || info.Size > ProcessFiles.LargeReadTransfer)
            throw new IOException("renderer document must be a bounded regular file");
        using var file = source.Open(path, 0);
        try
        {
            var data = new byte[(int)info.Size];
            var block = new byte[ProcessFiles.MaximumIo];
            int offset = 0;
            while (offset < data.Length)
            {
                int count = file.Read(block);
                if (count <= 0 || count > block.Length || count > data.Length - offset)
                    throw new IOException("renderer document changed while opening");
                block.AsSpan(0, count).CopyTo(data.AsSpan(offset));
                offset += count;
            }
            if (file.Read(block) != 0) throw new IOException("renderer document grew while opening");
            return new(path, data, info);
        }
        catch { file.Dispose(); throw; }
    }

    private RendererDocument Get(string path, out bool grant)
    {
        if (channel.Document(path) is { } selected) { grant = true; return selected; }
        grant = false;
        if (!path.StartsWith(_assetRoot, StringComparison.Ordinal)) throw new UnauthorizedAccessException();
        if (_assets.TryGetValue(path, out var asset)) return asset;
        foreach (var entry in manifest.Files)
        {
            if (entry.Path != path) continue;
            var data = new NativePackageStore().Read(path, entry.Length);
            Span<byte> digest = stackalloc byte[32]; Sha256.Hash(data, digest);
            if (data.Length != entry.Length || !Convert.ToHexString(digest).Equals(entry.Digest, StringComparison.OrdinalIgnoreCase))
                throw new IOException("renderer resource differs from signed manifest");
            asset = new(path, data, new((ulong)data.Length, (uint)(0x8000 | entry.Mode), 0, 0));
            _assets.Add(path, asset);
            return asset;
        }
        throw new FileNotFoundException();
    }
    public ProcessFileInfo Stat(string path) => Get(path, out _).Info;
    public ProcessFileInfo LStat(string path) => Stat(path);
    public IProcessFile Open(string path, ulong flags)
    {
        if (flags != 0) throw new UnauthorizedAccessException();
        var data = Get(path, out bool grant);
        return new Reader(channel, data.Path, data.Token, grant ? null : data);
    }
    private sealed class Reader(ProcessRenderer channel, string path, object token, RendererDocument? asset) : IProcessFile, ISeekableProcessFile
    {
        private int _at;
        private RendererDocument? Current
        {
            get
            {
                var data = asset ?? channel.Document(path);
                return ReferenceEquals(data?.Token, token) ? data : null;
            }
        }
        public int Read(byte[] buffer)
        {
            if (Current is not { } data) return -13;
            int count = Math.Min(buffer.Length, data.Bytes.Length - _at);
            data.Bytes.AsSpan(_at, count).CopyTo(buffer);
            _at += count;
            return count;
        }
        public long Seek(long offset, int origin)
        {
            if (Current is not { } data) return -13;
            long start = origin switch { 0 => 0, 1 => _at, _ => data.Bytes.Length };
            if (offset < -start || offset > data.Bytes.Length - start) return -22;
            return _at = (int)(start + offset);
        }
        public int Write(byte[] buffer) => -13;
        public int Flush() => -13;
        public (string, ProcessFileInfo)? Next() => throw new IOException("renderer resource is a regular file");
        public void Dispose() { }
    }
}
