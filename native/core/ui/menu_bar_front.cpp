// The menu bar's left island (ui/menu_bar.h): Vitro's mark, the app in front, and the app's own
// menus after its name (dev_docs/05-menu-bar-islands.md §9): laid out, drawn, and opened.
#include "ui/menu_bar.h"

#include <algorithm>
#include <cmath>

namespace vitro {

// Vitro's mark and the app in front from `x` (DIP); where the next entry starts.
float MenuBar::LayoutLeftIsland(float x)
{
    const float titlePad = TitlePad();
    if (Shows(L"vitro")) {
        items_.push_back({L"#vitro", x, x + LogoSize() + 2 * titlePad});
        x = items_.back().right;
    }
    if (front_) {
        const float name = std::min(kFrontNameMax * ContentScale(), std::ceil(TextWidth(front_->name, true)));
        const float icon = front_->icon.Empty() ? 0 : FrontIconSize() + FrontGap();
        items_.push_back({L"#front", x, x + icon + name + 2 * titlePad});
        x = items_.back().right;
    }
    titleCount_ = items_.size();
    return x;
}

// The app's own menus from `x`, as far as they fit before `limit` (DIP); the rest under ».
void MenuBar::LayoutAppMenus(float x, float limit)
{
    std::vector<Item> menus;
    firstHiddenMenu_ = 0;
    if (front_ && !front_->menus.empty()) {
        const float menuPad = MenuPad();
        const float more = std::ceil(TextWidth(L"\u00BB", false)) + 2 * menuPad;
        const size_t n = front_->menus.size();
        size_t i = 0;
        for (; i < n; ++i) {
            const float tw = std::ceil(TextWidth(front_->menus[i], false)) + 2 * menuPad;
            if (x + tw + (i + 1 < n ? more : 0) > limit)
                break;
            menus.push_back({L"#menu:" + std::to_wstring(i), x, x + tw});
            x += tw;
        }
        firstHiddenMenu_ = i;
        if (i < n && x + more <= limit)
            menus.push_back({L"#menu:more", x, x + more});
    }
    items_.insert(items_.begin() + std::ptrdiff_t(titleCount_), menus.begin(), menus.end());
    titleCount_ += menus.size();
}

void MenuBar::PaintLeftEntry(Canvas& c, const Item& it, D2D1_COLOR_F ink)
{
    const float mid = height_ / 2, cx = (it.left + it.right) / 2;
    const D2D1_RECT_F all = D2D1::RectF(it.left, 0, it.right, height_);
    const float textPx = TextPx();
    if (it.key == L"#vitro") { // where macOS has its apple: Vitro's four tiles, in the ink
        const float logo = LogoSize();
        const float cell = logo * 0.43f, l = cx - logo / 2, t = mid - logo / 2, r = 1.5f * ContentScale();
        const float alpha[4] = {1.f, 0.7f, 0.7f, 0.45f};
        for (int i = 0; i < 4; ++i) {
            D2D1_COLOR_F tile = ink;
            tile.a *= alpha[i];
            const float x = l + float(i % 2) * (logo - cell), y = t + float(i / 2) * (logo - cell);
            c.Fill(D2D1::RectF(x, y, x + cell, y + cell), r, tile);
        }
    } else if (it.key.starts_with(L"#menu:") && front_) { // one of the app's own menus, or the » of the rest
        const std::wstring which = it.key.substr(6);
        const std::wstring title = which == L"more" ? L"\u00BB" : front_->menus[std::stoul(which)];
        c.Text(title, all, textPx, ink, DWRITE_FONT_WEIGHT_NORMAL, 1);
    } else if (it.key == L"#front" && front_) { // the app in front: its icon, and its name in bold
        const float titlePad = TitlePad(), frontIcon = FrontIconSize();
        float x = it.left + titlePad;
        if (!front_->icon.Empty()) {
            c.Image(L"front", front_->icon, D2D1::RectF(x, mid - frontIcon / 2, x + frontIcon, mid + frontIcon / 2));
            x += frontIcon + FrontGap();
        }
        c.Text(front_->name, D2D1::RectF(x, 0, it.right - titlePad + 1, height_), textPx, ink, DWRITE_FONT_WEIGHT_SEMI_BOLD);
    }
}

void MenuBar::ForegroundChanged()
{
    if (!on_ || !foregroundApp)
        return;
    std::optional<MenuBarApp> front = foregroundApp(int(std::lround(FrontIconSize() * scale_)));
    const bool same = front.has_value() == front_.has_value() &&
                      (!front || (front->key == front_->key && front->name == front_->name && front->icon.pixels == front_->icon.pixels &&
                                  front->window == front_->window && front->menus == front_->menus));
    if (same)
        return;
    if (!front || !front_ || front->icon.pixels != front_->icon.pixels)
        surface_.ForgetImage(L"front"); // the cached bitmap of the icon shown before
    front_ = std::move(front);
    Layout();
    surface_.Invalidate();
}

int MenuBar::MenuAt(POINT screen) const
{
    const int i = ItemAt(POINT{screen.x - rect_.left, screen.y - rect_.top});
    if (i < 0 || size_t(i) >= items_.size() || !items_[size_t(i)].key.starts_with(L"#menu:"))
        return -1;
    const std::wstring which = items_[size_t(i)].key.substr(6);
    return which == L"more" ? kMenuMore : int(std::stoul(which));
}

void MenuBar::OpenAppMenu(int which)
{
    if (!front_ || !onAppMenuTitles)
        return;
    const std::wstring key = which == kMenuMore ? std::wstring(L"#menu:more") : L"#menu:" + std::to_wstring(which);
    const RECT anchor = EntryRect(key);
    if (IsRectEmpty(&anchor))
        return;
    std::vector<int> titles;
    if (which == kMenuMore)
        for (size_t i = firstHiddenMenu_; i < front_->menus.size(); ++i)
            titles.push_back(int(i));
    else
        titles.push_back(which);
    openMenu_ = which;
    surface_.Invalidate();
    SetTimer(surface_.Hwnd(), kMenuTimer, kMenuMs, nullptr);
    const POINT at{anchor.left, rect_.top + LONG(std::lround((Top() + height_ + 4) * scale_))};
    openingMenu_ = true;
    onAppMenuTitles(titles, at);
    openingMenu_ = false;
}

void MenuBar::AppMenuClosed()
{
    if (openingMenu_ || openMenu_ == -1)
        return;
    closedMenu_ = openMenu_;
    closedMenuAt_ = GetTickCount64();
    openMenu_ = -1;
    KillTimer(surface_.Hwnd(), kMenuTimer);
    surface_.Invalidate();
}

} // namespace vitro
