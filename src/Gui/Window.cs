using Cosmos.Kernel.System.Keyboard;
using Zenith.Core.Security;
using Zenith.Gui.Graphics;

namespace Zenith.Gui;

/// <summary>
/// Base class for every application window. The window manager owns position, size, focus and
/// chrome; subclasses only draw their content area and react to input inside it.
/// </summary>
internal abstract class Window
{
    /// <summary>The bar height of the chosen decoration (44 for Zenith; docs/design/decorations-concept.svg).</summary>
    public static int TitleBarHeight => Decorations.BarHeight(Decorations.Current);
    public const int ButtonSize = 32;

    protected Window(string title, int width, int height)
    {
        Title = title;
        Bounds = new Rect(0, 0, width, height);
    }

    public string Title { get; protected set; }
    private string? _appId;
    public string AppId { get => _appId ?? GetType().Name; internal set => _appId = value; }
    internal uint WorkspaceId { get; set; }
    public Credentials Identity { get; protected set; } = CredentialContext.Current;
    public Rect Bounds { get; private set; }
    private bool _isFocused;
    public bool IsFocused
    {
        get => _isFocused;
        internal set { if (_isFocused != value) { _isFocused = value; OnFocusChanged(value); } }
    }
    protected virtual void OnFocusChanged(bool focused) { }

    internal bool IsTiled { get; set; }
    internal bool TileHidden { get; set; }
    /// <summary>Left out of the scene for one compose while an animation draws the window itself.</summary>
    internal bool MotionHidden { get; set; }
    internal bool FloatingByChoice { get; set; }
    internal Rect? FloatingBounds { get; set; }

    public bool IsMinimized { get; internal set; }
    public bool IsMaximized { get; internal set; }
    /// <summary>Covers the whole screen without a title bar.</summary>
    public bool IsFullscreen { get; internal set; }
    public bool IsClosed { get; private set; }

    /// <summary>Where a maximized window goes back to.</summary>
    internal Rect RestoreBounds { get; set; }
    /// <summary>Where a snapped window (half or quarter of the screen) goes back to when dragged away; null when not snapped.</summary>
    internal Rect? SnapRestore { get; set; }
    /// <summary>Where a fullscreen window goes back to.</summary>
    internal Rect WindowedBounds { get; set; }

    /// <summary>Whether the user may resize and maximize the window. Fixed-layout windows say no.</summary>
    public virtual bool CanResize => true;
    /// <summary>The content is text the pointer edits or selects (the pointer shows a text beam there).</summary>
    public virtual bool TextContent => false;
    /// <summary>The native program that owns the window; 0 for the desktop's own windows.</summary>
    public virtual int OwnerPid => 0;
    public virtual (int Width, int Height) MaximumSize => (int.MaxValue, int.MaxValue);
    public virtual bool AllowMaterials => true;
    public virtual bool AllowBackgroundMaterials => false;
    public virtual bool UnifiedChrome => AllowBackgroundMaterials;
    // An area bound, not an allocation: wide captures sample at a quarter scale (HostMaterial).
    private readonly HostMaterial _contentMaterial = new(32 * 1024 * 1024);
    internal HostMaterial ChromeMaterial { get; } = new();

    /// <summary>The lower scene this window last captured its materials from, or -1 when unknown.</summary>
    internal long BackdropStamp { get; set; } = -1;
    internal Rect BackdropBounds { get; set; }
    internal long BackdropGeneration { get; set; } = -1;
    /// <summary>Set when Update reported new content while the window was below the top one.</summary>
    internal bool ContentChanged { get; set; }
    /// <summary>What the last Update that reported new content changed, relative to the content area;
    /// null when unknown (the whole window). Set by windows that know, such as native clients.</summary>
    internal Rect? UpdateDamage { get; set; }
    /// <summary>Screen area new content changed since the window was last drawn.</summary>
    internal Rect ContentDamage { get; set; }
    /// <summary>The last backdrop capture may have changed finished pixels anywhere in the window.</summary>
    internal virtual bool MaterialWhollyChanged => ChromeMaterial.WholeChanged || _contentMaterial.WholeChanged;
    /// <summary>Counts Update calls that reported new content: the compositor redraws a window whose count moved.</summary>
    internal int ContentVersion { get; set; }
    /// <summary>Set by the window manager for one draw when that lower scene has not changed.</summary>
    protected internal bool BackdropUnchanged { get; internal set; }
    /// <summary>Set for one draw when only this part of the scene under the window changed since its last
    /// capture (screen coordinates); empty when that is unknown.</summary>
    internal Rect BackdropDirty { get; set; }

    /// <summary>The smallest size the user can resize the window to.</summary>
    public virtual (int Width, int Height) MinimumSize => (300, 180);

    private int ChromeHeight => IsFullscreen ? 0 : TitleBarHeight;
    public Rect TitleBar => new(Bounds.X, Bounds.Y, Bounds.W, ChromeHeight);
    public Rect Content => new(Bounds.X, Bounds.Y + ChromeHeight, Bounds.W, Bounds.H - ChromeHeight);
    public Rect CloseButton => IsFullscreen ? new Rect(0, 0, 0, 0) : Decorations.Buttons(Decorations.Current, Bounds, CanResize).Close;
    public Rect MaximizeButton => IsFullscreen || !CanResize ? new Rect(0, 0, 0, 0) : Decorations.Buttons(Decorations.Current, Bounds, CanResize).Maximize;
    public Rect MinimizeButton => IsFullscreen ? new Rect(0, 0, 0, 0) : Decorations.Buttons(Decorations.Current, Bounds, CanResize).Minimize;

    /// <summary>The package icon on this window's taskbar pill.</summary>
    public string IconName => Zenith.Gui.Shell.AppRegistry.IconFor(Title);

    public virtual bool HasUnsavedChanges => false;
    public virtual bool CanClose => true;
    public virtual void Close() { if (CanClose) { ChromeMaterial.Dispose(); _contentMaterial.Dispose(); IsClosed = true; } }
    public virtual void EndSession() => Close();

    /// <summary>Moves or resizes the window; <see cref="OnResized"/> runs when the size changed.</summary>
    internal void SetBounds(Rect bounds, bool contentHeightChanged = false)
    {
        using var identity = CredentialContext.Enter(Identity);
        bool resized = bounds.W != Bounds.W || bounds.H != Bounds.H;
        Bounds = bounds;
        if (resized || contentHeightChanged)
        {
            OnResized();
        }
    }

    /// <summary>Called every frame. Return true when the content changed and needs a redraw (clocks, caret blink).</summary>
    public virtual bool Update() => false;
    public virtual bool UpdateWhenMinimized => false;

    /// <summary>Paints the content area. The surface is already clipped to <paramref name="content"/>.</summary>
    public virtual void CaptureBackdrop(Surface surface, Rect content)
        => _contentMaterial.Capture(surface, content, 0, Theme.Panel, AllowBackgroundMaterials && AllowMaterials && (MaterialResources.Policy.Effective & 4) != 0, BackdropUnchanged);

    protected void PaintBackground(Surface surface, Rect content)
    {
        if (_contentMaterial.Active && AllowMaterials) { _contentMaterial.Paint(surface, content, Theme.Panel); }
        else { surface.FillRect(content, Theme.WindowBackground); }
    }

    /// <summary>Meridian's layout: a sidebar on the base surface beside a rounded detail inset.
    /// Material windows keep their continuous background. Returns the detail rectangle.</summary>
    protected Rect PaintWorkspace(Surface surface, Rect content, int sidebar, int margin = 12)
    {
        var detail = new Rect(content.X + (sidebar > 0 ? sidebar + 2 * margin : margin), content.Y + margin,
            content.W - (sidebar > 0 ? sidebar + 3 * margin : 2 * margin), content.H - 2 * margin);
        if (_contentMaterial.Active && AllowMaterials) { _contentMaterial.Paint(surface, content, Theme.Panel); }
        else
        {
            surface.FillRect(content, Theme.Panel);
            surface.FillRoundRect(detail, Theme.WindowRadius, Theme.WindowBackground | 0xff000000U);
        }
        return detail;
    }

    public abstract void DrawContent(Surface surface, Rect content);

    /// <summary>The window changed size (resize or maximize); recompute layout here.</summary>
    protected virtual void OnResized()
    {
    }

    /// <summary>A left click inside the content area, in content-relative coordinates.</summary>
    public virtual void OnMouseDown(int x, int y)
    {
    }

    /// <summary>A right-button press inside the content area, in content-relative coordinates.</summary>
    public virtual void OnSecondaryPress(int x, int y)
    {
    }

    /// <summary>A middle-button press inside the content area, in content-relative coordinates.</summary>
    public virtual void OnMiddlePress(int x, int y)
    {
    }

    /// <summary>The pointer moved with the button held after a click in the content area (content-relative, may be outside it).</summary>
    public virtual void OnMouseDrag(int x, int y)
    {
    }

    /// <summary>The button was released after a click in the content area.</summary>
    public virtual void OnMouseUp(int x, int y)
    {
    }

    /// <summary>Mouse wheel over the window; positive scrolls back (up).</summary>
    public virtual void OnScrollAt(int delta, int x, int y) => OnScroll(delta);

    /// <summary>Pointer moved over the content with no button held (content-local).</summary>
    public virtual void OnPointerMove(int x, int y) { }
    public virtual void OnPointerLeave() { }

    public virtual void OnScroll(int delta)
    {
    }

    /// <summary>A key press while this window has focus.</summary>
    public virtual void OnKey(KeyEvent key)
    {
    }

    internal virtual void OnKeyEdges(System.ReadOnlySpan<ushort> edges) { }
    internal virtual void ResetKeyEdges() { }
}
