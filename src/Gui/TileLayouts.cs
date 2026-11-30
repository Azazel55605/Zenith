using System;
using System.Collections.Generic;
using Zenith.Gui.Graphics;

namespace Zenith.Gui;

/// <summary>How a desktop arranges its tiles. The numbers are stored in WM_LAYOUT.</summary>
internal enum TileLayout { Master = 0, Dwindle = 1, Bsp = 2, Grid = 3, Monocle = 4 }

internal static class TileLayouts
{
    public const int Count = 5;
    public static readonly string[] Names = Zenith.Core.Configuration.DesktopPreferences.TileLayoutNames;
    public static readonly string[] Titles = { "Master and stack", "Dwindle", "Binary space", "Grid", "Monocle" };

    public static bool TryParse(string name, out TileLayout layout)
    {
        int index = Array.IndexOf(Names, name);
        layout = (TileLayout)Math.Max(0, index);
        return index >= 0;
    }

    /// <summary>
    /// Arranges every layout except Master (see <see cref="AutoTileLayout.Arrange"/>). When the tiles cannot all meet their
    /// minimum sizes, the selected window and the most recently used others stay; the rest get empty slots and are
    /// reached by cycling, as Master's overflow pages are.
    /// </summary>
    /// <param name="priority">Indices into <paramref name="windows"/>, most recently focused first.</param>
    /// <param name="tree">The desktop's split tree for <see cref="TileLayout.Bsp"/>: leaf i is window i.</param>
    public static void Arrange<T>(TileLayout layout, Rect work, IReadOnlyList<AutoTileLayout.Limits> windows, IReadOnlyList<T> keys,
        int percent, int innerGap, int outerGap, int selected, IReadOnlyList<int> priority, TileTree<T>? tree, List<Rect> slots) where T : class
    {
        slots.Clear();
        for (int i = 0; i < windows.Count; i++) { slots.Add(default); }
        if (windows.Count == 0 || work.IsEmpty) { return; }
        int active = Math.Clamp(selected, 0, windows.Count - 1);
        if (layout == TileLayout.Monocle || windows.Count == 1)
        {
            slots[active] = Single(work, outerGap, windows[active]);
            return;
        }

        var cells = new List<Rect>(windows.Count);
        var shown = new List<int>(windows.Count);
        for (int i = 0; i < windows.Count; i++) { shown.Add(i); }
        if (layout == TileLayout.Bsp && tree is not null)
        {
            foreach (int gap in new[] { innerGap, 0 })
            {
                Rect area = Outer(work, outerGap, windows);
                var placed = new Dictionary<T, Rect>();
                tree.Arrange(area, gap, placed);
                bool fits = placed.Count == windows.Count;
                for (int i = 0; fits && i < windows.Count; i++) { fits = placed.TryGetValue(keys[i], out Rect r) && Meets(r, windows[i]); }
                if (!fits) { continue; }
                for (int i = 0; i < windows.Count; i++) { slots[i] = Fit(placed[keys[i]], windows[i]); }
                return;
            }
            layout = TileLayout.Dwindle;   // The tree cannot fit everything: fall back to fewer dwindle tiles.
        }

        // Fewer tiles until they fit: keep the selected window and then the most recently focused ones, in tile order.
        for (int count = windows.Count; count >= 2; count--)
        {
            shown.Clear();
            shown.Add(active);
            foreach (int index in priority)
            {
                if (shown.Count == count) { break; }
                if (index >= 0 && index < windows.Count && !shown.Contains(index)) { shown.Add(index); }
            }
            for (int i = 0; shown.Count < count && i < windows.Count; i++) { if (!shown.Contains(i)) { shown.Add(i); } }
            shown.Sort();
            foreach (int gap in new[] { innerGap, 0 })
            {
                Rect area = Outer(work, outerGap, windows);
                cells.Clear();
                if (layout == TileLayout.Grid) { Grid(area, shown.Count, gap, cells); }
                else { Dwindle(area, shown, windows, percent, gap, cells); }
                bool fits = true;
                for (int i = 0; fits && i < shown.Count; i++) { fits = Meets(cells[i], windows[shown[i]]); }
                if (!fits) { continue; }
                for (int i = 0; i < shown.Count; i++) { slots[shown[i]] = Fit(cells[i], windows[shown[i]]); }
                return;
            }
        }
        slots[active] = Single(work, outerGap, windows[active]);
    }

    private static Rect Single(Rect work, int outerGap, AutoTileLayout.Limits limits)
        => Fit(Inset(work, outerGap, limits.MinWidth, limits.MinHeight), limits);

    private static Rect Outer(Rect work, int gap, IReadOnlyList<AutoTileLayout.Limits> windows)
    {
        int width = 0, height = 0;
        foreach (var w in windows) { width = Math.Max(width, w.MinWidth); height = Math.Max(height, w.MinHeight); }
        return Inset(work, gap, width, height);
    }

    private static Rect Inset(Rect work, int gap, int minWidth, int minHeight)
    {
        int x = Math.Max(0, Math.Min(gap, (work.W - minWidth) / 2));
        int y = Math.Max(0, Math.Min(gap, (work.H - minHeight) / 2));
        return new(work.X + x, work.Y + y, work.W - 2 * x, work.H - 2 * y);
    }

    private static bool Meets(Rect cell, AutoTileLayout.Limits limits) => cell.W >= limits.MinWidth && cell.H >= limits.MinHeight;

    internal static Rect Fit(Rect cell, AutoTileLayout.Limits limits)
        => new(cell.X, cell.Y, Math.Min(cell.W, limits.MaxWidth), Math.Min(cell.H, limits.MaxHeight));

    /// <summary>Splits a rectangle along its longer side; <paramref name="percent"/> goes to the first part.</summary>
    internal static (Rect First, Rect Second) Split(Rect area, int percent, int gap, int firstMinimum = 0, int secondMinimum = 0)
    {
        bool across = area.W >= area.H;
        int span = across ? area.W : area.H;
        int divider = Math.Max(0, Math.Min(gap, span - firstMinimum - secondMinimum));
        int extent = span - divider;
        int first = (int)((long)extent * percent / 100);
        if (firstMinimum + secondMinimum <= extent) { first = Math.Clamp(first, firstMinimum, extent - secondMinimum); }
        return across
            ? (new Rect(area.X, area.Y, first, area.H), new Rect(area.X + first + divider, area.Y, extent - first, area.H))
            : (new Rect(area.X, area.Y, area.W, first), new Rect(area.X, area.Y + first + divider, area.W, extent - first));
    }

    /// <summary>Each tile takes part of what is left, alternating sides: the first split uses the master share.</summary>
    private static void Dwindle(Rect area, List<int> shown, IReadOnlyList<AutoTileLayout.Limits> windows, int percent, int gap, List<Rect> cells)
    {
        for (int i = 0; i < shown.Count; i++)
        {
            if (i == shown.Count - 1) { cells.Add(area); return; }
            bool across = area.W >= area.H;
            var own = windows[shown[i]];
            int rest = 0;
            for (int j = i + 1; j < shown.Count; j++) { rest = Math.Max(rest, across ? windows[shown[j]].MinWidth : windows[shown[j]].MinHeight); }
            var (first, second) = Split(area, i == 0 ? percent : 50, gap, across ? own.MinWidth : own.MinHeight, rest);
            cells.Add(first);
            area = second;
        }
    }

    /// <summary>Rows of equal tiles; a short last row shares its width among fewer tiles.</summary>
    private static void Grid(Rect area, int count, int gap, List<Rect> cells)
    {
        int columns = 1;
        while (columns * columns < count) { columns++; }
        int rows = (count + columns - 1) / columns;
        if (area.H > area.W) { (columns, rows) = (rows, columns); }
        // Portrait: the same grid turned, so columns hold the tiles in order.
        bool portrait = area.H > area.W;
        int lines = portrait ? columns : rows, per = portrait ? rows : columns;
        int along = portrait ? area.W : area.H, across = portrait ? area.H : area.W;
        int at = 0;
        for (int line = 0; line < lines; line++)
        {
            int start = line * (along - gap * (lines - 1)) / lines + line * gap;
            int end = (line + 1) * (along - gap * (lines - 1)) / lines + line * gap;
            int inLine = Math.Min(per, count - at);
            for (int k = 0; k < inLine; k++, at++)
            {
                int a = k * (across - gap * (inLine - 1)) / inLine + k * gap;
                int b = (k + 1) * (across - gap * (inLine - 1)) / inLine + k * gap;
                cells.Add(portrait ? new Rect(area.X + start, area.Y + a, end - start, b - a)
                                   : new Rect(area.X + a, area.Y + start, b - a, end - start));
            }
        }
    }
}

/// <summary>
/// A desktop's binary split tree for the BSP layout. A new tile splits the focused tile; closing a tile gives its space
/// to its sibling. Each split runs along the longer side of its area when arranged, so the tree also suits a
/// rotated or resized display.
/// </summary>
internal sealed class TileTree<T> where T : class
{
    private sealed class Node
    {
        public T? Leaf;
        public Node? First, Second, Parent;
        public int Percent = 50;
    }

    private Node? _root;
    private readonly Dictionary<T, Node> _leaves = new();

    public int Count => _leaves.Count;
    public bool Contains(T key) => _leaves.ContainsKey(key);

    /// <summary>Removes keys that left and adds new ones, each splitting <paramref name="focused"/> (or the last tile).</summary>
    public void Sync(IReadOnlyList<T> keys, T? focused)
    {
        var keep = new HashSet<T>(keys);
        var gone = new List<T>();
        foreach (T key in _leaves.Keys) { if (!keep.Contains(key)) { gone.Add(key); } }
        foreach (T key in gone) { Remove(key); }
        T? last = null;
        foreach (T key in keys)
        {
            if (_leaves.ContainsKey(key)) { last = key; continue; }
            T? target = focused is not null && _leaves.ContainsKey(focused) ? focused : last;
            Insert(key, target);
            last = key;
        }
    }

    private void Insert(T key, T? beside)
    {
        var leaf = new Node { Leaf = key };
        _leaves[key] = leaf;
        Node? at = beside is not null && _leaves.TryGetValue(beside, out Node? found) && found != leaf ? found : null;
        if (_root is null) { _root = leaf; return; }
        at ??= Deepest(_root);
        var split = new Node { Parent = at.Parent, First = at, Second = leaf };
        if (at.Parent is null) { _root = split; }
        else if (at.Parent.First == at) { at.Parent.First = split; }
        else { at.Parent.Second = split; }
        at.Parent = split; leaf.Parent = split;
    }

    private static Node Deepest(Node node)
    {
        while (node.Leaf is null) { node = node.Second!; }
        return node;
    }

    public void Remove(T key)
    {
        if (!_leaves.Remove(key, out Node? leaf)) { return; }
        Node? parent = leaf.Parent;
        if (parent is null) { _root = null; return; }
        Node sibling = parent.First == leaf ? parent.Second! : parent.First!;
        sibling.Parent = parent.Parent;
        if (parent.Parent is null) { _root = sibling; }
        else if (parent.Parent.First == parent) { parent.Parent.First = sibling; }
        else { parent.Parent.Second = sibling; }
    }

    public void Swap(T a, T b)
    {
        if (!_leaves.TryGetValue(a, out Node? first) || !_leaves.TryGetValue(b, out Node? second)) { return; }
        first.Leaf = b; second.Leaf = a;
        _leaves[a] = second; _leaves[b] = first;
    }

    /// <summary>Moves the split beside <paramref name="key"/> so its tile grows by <paramref name="delta"/> percentage points.</summary>
    public bool Adjust(T key, int delta)
    {
        if (!_leaves.TryGetValue(key, out Node? leaf) || leaf.Parent is not Node parent) { return false; }
        int sign = parent.First == leaf || Contains(parent.First!, leaf) ? 1 : -1;
        int next = Math.Clamp(parent.Percent + sign * delta, 15, 85);
        if (next == parent.Percent) { return false; }
        parent.Percent = next;
        return true;
    }

    private static bool Contains(Node node, Node leaf)
    {
        for (Node? n = leaf; n is not null; n = n.Parent) { if (n == node) { return true; } }
        return false;
    }

    public void Arrange(Rect area, int gap, Dictionary<T, Rect> result)
    {
        if (_root is not null) { Arrange(_root, area, gap, result); }
    }

    private static void Arrange(Node node, Rect area, int gap, Dictionary<T, Rect> result)
    {
        if (node.Leaf is T leaf) { result[leaf] = area; return; }
        var (first, second) = TileLayouts.Split(area, node.Percent, gap);
        Arrange(node.First!, first, gap, result);
        Arrange(node.Second!, second, gap, result);
    }
}
