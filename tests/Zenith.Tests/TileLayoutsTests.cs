using System.Collections.Generic;
using System.Linq;
using Xunit;
using Zenith.Gui;
using Zenith.Gui.Graphics;
using Limits = Zenith.Gui.AutoTileLayout.Limits;

namespace Zenith.Tests;

public class TileLayoutsTests
{
    private static readonly Limits Compact = new(320, 284, int.MaxValue, int.MaxValue);
    private static readonly Limits Native = new(600, 524, int.MaxValue, int.MaxValue);
    private static readonly Rect Work = new(0, 40, 1280, 760);

    private sealed class Key(int id) { public int Id { get; } = id; public override string ToString() => "w" + Id; }

    private static List<Rect> Arrange(TileLayout layout, Rect work, Limits[] windows, int selected = 0, int[]? priority = null,
        TileTree<Key>? tree = null, Key[]? keys = null, int innerGap = 0, int outerGap = 0, int split = 50)
    {
        keys ??= Enumerable.Range(0, windows.Length).Select(i => new Key(i)).ToArray();
        priority ??= Enumerable.Range(0, windows.Length).ToArray();
        tree?.Sync(keys, keys.Length > 0 ? keys[selected] : null);
        var slots = new List<Rect>();
        TileLayouts.Arrange(layout, work, windows, keys, split, innerGap, outerGap, selected, priority, tree, slots);
        Assert.Equal(windows.Length, slots.Count);
        for (int i = 0; i < slots.Count; i++)
        {
            Rect slot = slots[i];
            if (slot.IsEmpty) { continue; }
            Assert.True(work.Contains(slot.X, slot.Y) && work.Contains(slot.Right - 1, slot.Bottom - 1), slot.ToString());
            Assert.True(slot.W >= windows[i].MinWidth && slot.H >= windows[i].MinHeight, slot.ToString());
            for (int j = 0; j < i; j++) { Assert.True(slot.Intersect(slots[j]).IsEmpty, slot + " overlaps " + slots[j]); }
        }
        return slots;
    }

    private static long Area(IEnumerable<Rect> slots) => slots.Where(s => !s.IsEmpty).Sum(s => (long)s.W * s.H);

    [Theory]
    [InlineData(1)]
    [InlineData(2)]
    [InlineData(3)]
    public void CompactClientsAllShowAndFillTheWorkArea(int number)
    {
        var layout = (TileLayout)number;
        for (int n = 1; n <= (layout == TileLayout.Grid ? 6 : 4); n++)
        {
            var slots = Arrange(layout, Work, Enumerable.Repeat(Compact, n).ToArray(), tree: new TileTree<Key>());
            Assert.All(slots, s => Assert.False(s.IsEmpty));
            Assert.Equal((long)Work.W * Work.H, Area(slots));
        }
    }

    [Fact]
    public void DwindleSplitsWhatIsLeftAlongItsLongerSide()
    {
        var slots = Arrange(TileLayout.Dwindle, Work, [Compact, Compact, Compact, Compact]);
        Assert.Equal(new Rect(0, 40, 640, 760), slots[0]);
        Assert.Equal(new Rect(640, 40, 640, 380), slots[1]);
        Assert.Equal(new Rect(640, 420, 320, 380), slots[2]);
        Assert.Equal(new Rect(960, 420, 320, 380), slots[3]);
    }

    [Fact]
    public void GridKeepsEqualRowsAndWidensAShortLastRow()
    {
        var slots = Arrange(TileLayout.Grid, Work, Enumerable.Repeat(Compact, 5).ToArray(), innerGap: 8);
        Assert.Equal(3, slots.Take(3).Select(s => s.Y).Distinct().Count() == 1 ? 3 : 0);
        Assert.Equal(slots[3].Y, slots[4].Y);
        Assert.True(slots[3].W > slots[0].W);
        Assert.Equal(8, slots[1].X - slots[0].Right);
        Assert.Equal(8, slots[3].Y - slots[0].Bottom);
    }

    [Fact]
    public void MonocleGivesTheSelectedWindowTheWorkArea()
    {
        var slots = Arrange(TileLayout.Monocle, Work, [Compact, Compact, Compact], selected: 1, outerGap: 10);
        Assert.True(slots[0].IsEmpty && slots[2].IsEmpty);
        Assert.Equal(new Rect(10, 50, 1260, 740), slots[1]);
    }

    [Fact]
    public void LargeMinimumsKeepTheSelectedAndRecentWindows()
    {
        // Two 600x524 tiles fit across 1280x760; four do not.
        var slots = Arrange(TileLayout.Grid, Work, [Native, Native, Native, Native], selected: 3, priority: [3, 1, 0, 2]);
        Assert.False(slots[3].IsEmpty);
        Assert.False(slots[1].IsEmpty);
        Assert.True(slots[0].IsEmpty && slots[2].IsEmpty);
    }

    [Fact]
    public void BspNewTilesSplitTheFocusedTile()
    {
        var tree = new TileTree<Key>();
        Key a = new(0), b = new(1), c = new(2);
        tree.Sync([a], a);
        tree.Sync([a, b], a);
        // c opens while a is focused: a's half is split, b keeps the right half.
        tree.Sync([a, b, c], a);
        var placed = new Dictionary<Key, Rect>();
        tree.Arrange(Work, 0, placed);
        Assert.Equal(new Rect(640, 40, 640, 760), placed[b]);
        Assert.Equal(new Rect(0, 40, 640, 380), placed[a]);
        Assert.Equal(new Rect(0, 420, 640, 380), placed[c]);

        // Closing a gives its space to c; swapping exchanges places.
        tree.Sync([b, c], b);
        placed.Clear(); tree.Arrange(Work, 0, placed);
        Assert.Equal(new Rect(0, 40, 640, 760), placed[c]);
        tree.Swap(b, c);
        placed.Clear(); tree.Arrange(Work, 0, placed);
        Assert.Equal(new Rect(0, 40, 640, 760), placed[b]);
    }

    [Fact]
    public void BspAdjustGrowsTheFocusedSideOfItsSplit()
    {
        var tree = new TileTree<Key>();
        Key a = new(0), b = new(1);
        tree.Sync([a, b], a);
        Assert.True(tree.Adjust(b, 10));
        var placed = new Dictionary<Key, Rect>();
        tree.Arrange(Work, 0, placed);
        Assert.Equal(768, placed[b].W);
        Assert.True(tree.Adjust(a, 10));
        placed.Clear(); tree.Arrange(Work, 0, placed);
        Assert.Equal(640, placed[a].W);
    }

    [Fact]
    public void BspThatCannotFitFallsBackToFewerTiles()
    {
        var keys = Enumerable.Range(0, 4).Select(i => new Key(i)).ToArray();
        var slots = Arrange(TileLayout.Bsp, Work, [Native, Native, Native, Native], selected: 2, priority: [2, 0, 1, 3],
            tree: new TileTree<Key>(), keys: keys);
        Assert.False(slots[2].IsEmpty);
        Assert.Equal(2, slots.Count(s => !s.IsEmpty));
    }

    [Fact]
    public void LayoutNamesMatchTheStoredPreference()
    {
        Assert.Equal(TileLayouts.Count, TileLayouts.Names.Length);
        Assert.True(TileLayouts.TryParse("bsp", out TileLayout bsp));
        Assert.Equal(TileLayout.Bsp, bsp);
        Assert.False(TileLayouts.TryParse("spiral", out _));
    }
}
