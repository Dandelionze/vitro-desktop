using System.Numerics;
using Microsoft.UI;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Automation;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;
using Microsoft.UI.Xaml.Shapes;
using Windows.Foundation;
using Windows.UI;

namespace Vitro.Settings;

// A before-and-after comparison: two pictures of one scene, one over the other, split by a handle the
// pointer drags, each side labelled. The design page's two materials and the material page's glass
// effect (glassStyle) use it. Left shows Left, right shows Right: the caller sets their backgrounds (the
// pictures) and may lay things over them (LeftLayer, RightLayer).
internal sealed class CompareSlider
{
    public Grid Stage { get; }
    public Border Left { get; }
    public Border Right { get; }
    public Grid LeftLayer { get; } = new();
    public Grid RightLayer { get; } = new();
    public double Width { get; private set; }
    // The stage's width changed (the pictures are rendered at it).
    public event Action<double>? WidthChanged;

    public CompareSlider(double height, string leftTag, string rightTag, string name, double radius = 20,
                         VerticalAlignment tagSide = VerticalAlignment.Top)
    {
        var right = Right = new Border { CornerRadius = new CornerRadius(radius), Child = RightLayer };
        var left = Left = new Border { CornerRadius = new CornerRadius(radius), Child = LeftLayer };
        // Keep the split's XAML rectangle clip on a separate, unrounded host: XAML otherwise replaces
        // the same visual Clip used for the picture's continuous boundary.
        var reveal = new Grid { Children = { left } };
        var split = new Rectangle { Width = 2, Fill = new SolidColorBrush(Color.FromArgb(230, 255, 255, 255)), HorizontalAlignment = HorizontalAlignment.Left };
        var knob = new Border
        {
            Width = 30,
            Height = 30,
            CornerRadius = new CornerRadius(15),
            Background = new SolidColorBrush(Color.FromArgb(240, 255, 255, 255)),
            HorizontalAlignment = HorizontalAlignment.Left,
            VerticalAlignment = VerticalAlignment.Center,
            Child = new FontIcon { Glyph = "", FontSize = 12, Foreground = new SolidColorBrush(Color.FromArgb(200, 0x1D, 0x1D, 0x1F)) },
            Shadow = new ThemeShadow(),
            Translation = new Vector3(0, 0, 8),
        };
        Border Tag(string text, HorizontalAlignment side) => new()
        {
            HorizontalAlignment = side,
            VerticalAlignment = tagSide,
            Margin = new Thickness(12),
            CornerRadius = new CornerRadius(8),
            Padding = new Thickness(8, 3, 8, 4),
            Background = new SolidColorBrush(Color.FromArgb(150, 0, 0, 0)),
            Child = new TextBlock { Text = text, FontSize = 12, Foreground = new SolidColorBrush(Colors.White) },
            IsHitTestVisible = false,
        };
        Stage = new Grid { Height = height, Background = new SolidColorBrush(Colors.Transparent) };
        Stage.Children.Add(right);
        Stage.Children.Add(reveal);
        Stage.Children.Add(split);
        Stage.Children.Add(knob);
        Stage.Children.Add(Tag(leftTag, HorizontalAlignment.Left));
        Stage.Children.Add(Tag(rightTag, HorizontalAlignment.Right));
        Stage.Children.Add(new Border
        {
            CornerRadius = new CornerRadius(radius),
            BorderThickness = new Thickness(1),
            BorderBrush = new SolidColorBrush(Color.FromArgb(31, 0, 0, 0)),
            IsHitTestVisible = false,
        });
        AutomationProperties.SetName(Stage, name);

        double at = 0.5;
        void Place()
        {
            double x = Math.Round(Width * at);
            reveal.Clip = new RectangleGeometry { Rect = new Rect(0, 0, Math.Max(0, x), height) };
            split.Translation = new Vector3((float)(x - 1), 0, 0);
            knob.Translation = new Vector3((float)(x - 15), 0, 8);
        }
        bool dragging = false;
        void MoveTo(Microsoft.UI.Input.PointerPoint p)
        {
            at = Math.Clamp(p.Position.X / Math.Max(1, Width), 0.04, 0.96);
            Place();
        }
        Stage.PointerPressed += (_, e) =>
        {
            dragging = Stage.CapturePointer(e.Pointer);
            MoveTo(e.GetCurrentPoint(Stage));
        };
        Stage.PointerMoved += (_, e) =>
        {
            if (dragging) MoveTo(e.GetCurrentPoint(Stage));
        };
        Stage.PointerReleased += (_, e) => { dragging = false; Stage.ReleasePointerCapture(e.Pointer); };
        Stage.PointerCaptureLost += (_, _) => dragging = false;
        Stage.SizeChanged += (_, e) =>
        {
            Width = e.NewSize.Width;
            Place();
            WidthChanged?.Invoke(Width);
        };
    }
}
