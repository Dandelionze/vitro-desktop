// Desktop fences (docs/FENCES.md): boxes of glass on the desktop, each showing a folder of its own.
// This is their pure part: where a fence may stand and how far it hides when docked on an edge
// (screen px in and out), the drawer that slides a docked fence out and back, the folder name a
// title becomes, and fences.json. No window, no device.
#pragma once

#include <windows.h>
#include <d2d1.h>
#include <oleidl.h>

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace vitro {

enum class FenceDock { None, Left, Top, Right, Bottom };
enum class FenceView { Icons, List };
enum class FenceSort { Name, Kind, Modified, Custom };

constexpr float kFenceMinW = 160, kFenceMinH = 96;  // DIP
constexpr float kFenceDefaultW = 360, kFenceDefaultH = 240;
constexpr float kFenceTitleH = 32;                  // the title bar, and all of a rolled-up fence
constexpr float kFenceSnapDip = 24;                 // released this near a work area edge: docked
constexpr float kFenceTriggerDip = 6;               // how deep the edge wakes a hidden docked fence
constexpr double kFenceDwellMs = 150;               // the pointer on the edge this long: out it slides
constexpr double kFenceLeaveMs = 400;               // the pointer gone this long: back it goes

struct Fence {
    std::wstring id;
    std::wstring title;
    std::wstring folder;  // full path
    bool managed = false; // a folder Vitro made (renamed with the title), or one mapped
    std::wstring display; // device interface ID
    float x = 40, y = 40, w = kFenceDefaultW, h = kFenceDefaultH; // DIP from the work area's top left
    bool rolledUp = false;
    FenceDock dock = FenceDock::None;
    FenceView view = FenceView::Icons;
    FenceSort sort = FenceSort::Name;
    std::vector<std::wstring> order; // custom sort: file names, first first
    bool operator==(const Fence&) const = default;
};

// ---- geometry (screen px) ----------------------------------------------------------------------

// A fence's rectangle on a work area at `scale`: its DIP place, its size at least the minimum (the
// title bar's height when rolled up) and at most the work area's, moved wholly inside it.
RECT FenceRect(const Fence& f, const RECT& work, float scale);

// Back from screen px to the fence's DIP place and size (the inverse of FenceRect, before clamping).
void StoreFenceRect(Fence& f, const RECT& r, const RECT& work, float scale);

// The edge a fence released at `r` docks on: the work area edge it is nearest, when that is within
// kFenceSnapDip; None otherwise. Ties go to the side edges (left, right), then top, then bottom.
FenceDock DockFor(const RECT& r, const RECT& work, float scale);

// A docked fence moved flush against its edge (the rectangle `r` is otherwise kept).
RECT FlushToEdge(const RECT& r, FenceDock dock, const RECT& work);

// A docked fence's title band: its side against its edge, which stays while the rest hides behind
// it. On the top or bottom edge its title bar (at the bottom of the fence on the bottom edge); on a
// side edge a strip kFenceSideBand wide holding its glyph and count. Undocked: the title bar on top.
// Content DIP of a w x h fence.
constexpr float kFenceSideBand = 36;
D2D1_RECT_F FenceTitleBand(FenceDock dock, float w, float h);
// Where its items go: all of it but the band.
D2D1_RECT_F FenceBody(FenceDock dock, float w, float h);
// What of a docked fence shows at `reveal` (0 hidden, 1 out): the band and that much of the body
// beyond it, against the edge. Content DIP.
D2D1_RECT_F FenceRevealed(FenceDock dock, float w, float h, float reveal);
// The band of a docked fence standing at `r` (flush with its edge), screen px: what stays on the
// desktop while it hides.
RECT FenceBandRect(const RECT& r, FenceDock dock, float scale);

// The stretch of the work area's edge that wakes a hidden docked fence: its span along the edge,
// kFenceTriggerDip deep (at least 2 px, so the very last pixel row counts).
RECT EdgeTriggerRect(const RECT& r, FenceDock dock, const RECT& work, float scale);

// A fence docked on the top edge while a bar holds that edge (the menu bar: the work area starts
// below the screen's top) hides behind the bar with no band on the desktop, and wakes at the
// screen's very top: TuckedTriggerRect, the screen's top kFenceTriggerDip along the fence.
bool FenceTuckedUnderBar(FenceDock dock, const RECT& work, const RECT& bounds);
RECT TuckedTriggerRect(const RECT& r, const RECT& bounds, float scale);

// A menu bar on a display, as the top fences see it: the row its entries stand in and the parts of
// that row they take (its islands, or a strip's two groups), screen px; `clear`: what is behind the
// row shows between them (the islands, the transparent strip).
struct FenceBarRow {
    HMONITOR monitor = nullptr;
    RECT row{};
    std::vector<RECT> taken;
    bool clear = false;
};

// How far apart (DIP) a band set into the bar's row stays from the bar's islands.
constexpr float kFenceBarGapDip = 6;

// A hidden docked fence's band (empty: none on screen) and the edge that wakes it, screen px. On
// the top edge under a menu bar (FenceTuckedUnderBar): where the bar is clear over the fence's span,
// the band stands in the bar's row as part of the bar (`inRow`) and the screen's top wakes it; where
// an island is over it, the band shows below the bar, woken there as with no bar; behind an opaque
// bar, or a bar not known, no band, and the screen's top wakes it.
struct FenceEdge {
    RECT band{}, trigger{};
    bool inRow = false;
};
FenceEdge FenceEdgeOf(const RECT& r, FenceDock dock, const RECT& work, const RECT& bounds, const FenceBarRow* bar, float scale);

// The borders that resize a fence from content point (x, y) DIP of a w x h fence: a mask of
// kGripLeft ... kGripBottom, 0 inside. A rolled-up fence resizes only sideways.
constexpr int kGripLeft = 1, kGripTop = 2, kGripRight = 4, kGripBottom = 8;
constexpr float kFenceGripDip = 6;
int FenceGripAt(float x, float y, float w, float h, bool rolledUp);

// `down` (screen px) with the borders in `grips` moved by (dx, dy), never smaller than minW x minH:
// a border that would pass the minimum stops there, the opposite one stays.
RECT ResizeFence(const RECT& down, int grips, LONG dx, LONG dy, LONG minW, LONG minH);

// ---- the items ----------------------------------------------------------------------------------

// What the order of a fence's items needs of each.
struct FenceEntry {
    std::wstring name;
    bool folder = false;
    int kind = 0;         // a rank of its kind (FolderItemKind)
    int64_t modified = 0; // FILETIME ticks
};

// The order to show `entries` in (indices): folders first, then by name (as Explorer does) for Name;
// by kind, then name, for Kind; newest first for Modified; Custom: the names in `custom` first, in
// its order, then the rest by name. Names compare as the user's locale and digits as numbers.
std::vector<size_t> FenceOrder(const std::vector<FenceEntry>& entries, FenceSort sort, const std::vector<std::wstring>& custom);

// Where the items go inside a fence's body (FenceBody): a grid of icon cells (as many columns as
// fit, stretched to the width) or one row each in a list.
struct FenceLayout {
    float left = 0, top = kFenceTitleH; // where the items start
    float padX = 8, padY = 6;
    float cellW = 0, cellH = 0;
    int cols = 1;
    float contentH = 0; // all the rows, padding included
    float viewH = 0;    // what of them shows
};

constexpr float kFenceIconCellW = 84, kFenceIconCellH = 88, kFenceIcon = 40;
constexpr float kFenceListRowH = 28, kFenceListIcon = 18;

FenceLayout LayoutFence(FenceView view, const D2D1_RECT_F& body, size_t count);
// An undocked fence w x h DIP: its body below the title bar.
inline FenceLayout LayoutFence(FenceView view, float w, float h, size_t count) { return LayoutFence(view, FenceBody(FenceDock::None, w, h), count); }
// The cell of the i-th item shown, content DIP, scrolled by `scroll`.
D2D1_RECT_F FenceCell(const FenceLayout& l, size_t i, float scroll);
// The item under (x, y) content DIP, or -1.
int FenceItemAt(const FenceLayout& l, float x, float y, float scroll, size_t count);
// `scroll` kept between 0 and as far as the rows go past the view.
float ClampFenceScroll(const FenceLayout& l, float scroll);

// What a drop of files on a fence does, by the keys held (MK_CONTROL, MK_SHIFT), as Explorer decides:
// Ctrl copies, Shift moves; else a move on the same volume, a copy across volumes. The other of the
// two when the source does not allow it (`allowed`: DROPEFFECT_*), none when neither, or when the
// files are already in the fence's folder.
DWORD FenceDropEffect(DWORD keyState, bool sameVolume, bool alreadyThere, DWORD allowed);

// ---- the drawer ---------------------------------------------------------------------------------

// Whether a docked fence is out. Fed the pointer each tick: it slides out after the pointer has
// stayed on the edge's trigger for kFenceDwellMs (at once while files are dragged there), stays out
// while the pointer is over the fence or something holds it (a menu, a rename, a drag of its own),
// and goes back kFenceLeaveMs after the pointer left.
class FenceDrawer {
public:
    struct Input {
        double nowMs = 0;
        bool onTrigger = false; // the pointer on the edge's trigger stretch
        bool overFence = false; // the pointer over the fence's window (out or not)
        bool dragging = false;  // files are being dragged (by anyone)
        bool held = false;      // a menu, a rename or a drag of the fence's own
    };

    // True: the fence should be out.
    bool Update(const Input& in);
    bool Out() const { return out_; }
    // Out now, as if the pointer had just left it: a fence just docked, or its band clicked.
    void Open(double nowMs);
    void Reset();

private:
    bool out_ = false;
    double triggerSince_ = -1; // when the pointer came onto the trigger
    double leftAt_ = -1;       // when the pointer left the fence while out
};

// ---- folders ------------------------------------------------------------------------------------

// A folder name from a title: no characters Windows refuses in names, no control characters, no
// trailing dots or spaces, not a reserved device name (CON, NUL, COM1 ...: "_" is added), at most
// 120 characters; `fallback` when nothing is left.
std::wstring FenceFolderName(const std::wstring& title, const std::wstring& fallback = L"Fence");

// `name`, or "name (2)", "name (3)" ... : the first that `taken` says is free (case is ignored by
// the callers' file system, so `taken` is asked with the name as it would be made).
std::wstring UniqueFolderName(const std::wstring& name, const std::function<bool(const std::wstring&)>& taken);

// ---- fences.json --------------------------------------------------------------------------------

// Parses fences.json. False (and `out` empty) when it is not a fences document at all; entries
// without an id or a folder are dropped, unknown values take their defaults, sizes their minimum.
bool ParseFencesJson(const std::wstring& text, std::vector<Fence>& out);
std::wstring SerializeFencesJson(const std::vector<Fence>& fences);

// A new id: 32 hex digits from a GUID.
std::wstring NewFenceId();

} // namespace vitro
