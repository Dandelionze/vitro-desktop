#include "ui/widget_faces_internal.h"
#include "ui/widget_registry.h"
#include "localization.h"

#include <cmath>
#include <ctime>

namespace vitro {
namespace {
std::wstring DurationLabel(int64_t minutes, bool shortForm)
{
    const int64_t unit = minutes >= 1440 ? 1440 : minutes >= 60 ? 60 : 1;
    std::wstring text = std::to_wstring(minutes / unit) + (unit == 1440 ? L"d" : unit == 60 ? L"h" : L"m");
    if (!shortForm && minutes % unit)
        text += L" " + DurationLabel(minutes % unit, true);
    return text;
}

enum class Provider { Claude, Codex, Antigravity };

const wchar_t* NameOf(Provider p) { return p == Provider::Claude ? L"Claude" : p == Provider::Codex ? L"Codex" : L"Antigravity"; }

void ProviderMark(const WidgetFaceArgs& a, float y, Provider provider, D2D1_COLOR_F accent)
{
    const bool moving = WidgetOptionValue(a.kind, a.content, L"icon") == L"animated";
    constexpr float tau = 6.2831853f;
    const float phase = moving ? float(GetTickCount64() % 3600) * tau / 3600.f : 0.f;
    constexpr float x = 28;
    y += 12;
    if (provider == Provider::Antigravity) {
        // An arch whose dot floats above it, bobbing against gravity.
        a.c.Capsule(x - 9, y + 8, x - 3.5f, y - 5, accent, 3.2f);
        a.c.Capsule(x + 9, y + 8, x + 3.5f, y - 5, accent, 3.2f);
        a.c.Capsule(x - 3.5f, y - 5, x + 3.5f, y - 5, accent, 3.2f);
        a.c.Circle(x, y + 4 - 2.f * std::sin(phase * 2), 2.6f, accent);
        return;
    }
    if (provider == Provider::Claude) {
        // Twelve slightly irregular rays, with a slow turn and a breathing outline.
        for (int i = 0; i < 12; ++i) {
            const float angle = float(i) * tau / 12 + 0.14f + 0.24f * std::sin(phase);
            const float r = 10.6f + 0.6f * std::sin(float(i) * 5.f) + 0.8f * std::sin(phase);
            a.c.Capsule(x, y, x + r * std::cos(angle), y + r * std::sin(angle), accent, 2.65f);
        }
        return;
    }
    // The terminal floats as one shape. Pulse the underscore without hiding it.
    y += 1.25f * std::sin(phase);
    a.c.Circle(x - 5.6f, y + 1, 6.7f, accent);
    a.c.Circle(x - 1, y - 2.4f, 7.8f, accent);
    a.c.Circle(x + 5.4f, y, 7.2f, accent);
    a.c.Capsule(x - 5, y + 2, x + 5, y + 2, accent, 11);
    const auto ink = D2D1::ColorF(0xffffff);
    a.c.Capsule(x - 6, y - 3, x - 2.6f, y, ink, 1.9f);
    a.c.Capsule(x - 2.6f, y, x - 6, y + 3, ink, 1.9f);
    a.c.Capsule(x, y + 3, x + 5, y + 3, WidgetAlpha(ink, moving ? 0.68f + 0.32f * std::cos(phase * 3) : 1.f), 1.9f);
}

void Section(const WidgetFaceArgs& a, Provider provider, float y)
{
    const auto& v = a.world.accounts;
    const bool claude = provider == Provider::Claude;
    const auto& s = claude ? v.claude : provider == Provider::Codex ? v.codex : v.antigravity;
    const float right = a.fw - 16;
    const auto accent = claude ? a.p.orange : provider == Provider::Codex ? a.p.blue : a.p.green;
    constexpr auto bold = DWRITE_FONT_WEIGHT_SEMI_BOLD;
    a.c.Fill(D2D1::RectF(11, y - 5, 45, y + 29), 10, WidgetAlpha(accent, 0.14f));
    ProviderMark(a, y, provider, accent);
    a.c.Text(NameOf(provider), D2D1::RectF(54, y, right, y + 24), 16, a.p.text, bold);
    const bool wide = a.fw > 200;
    // The current account's name, in the pill on wide cards and at the foot of narrow ones.
    const std::wstring who = s.label.empty() ? std::wstring(Tr(L"Remaining")) : s.label;
    if (wide) {
        a.c.Fill(D2D1::RectF(right - 150, y + 1, right, y + 23), 11, WidgetAlpha(accent, 0.14f));
        a.c.Text(who, D2D1::RectF(right - 146, y, right - 4, y + 24), 12, a.p.text, bold, 1);
    }
    std::wstring status = s.status.empty() ? std::wstring() : std::wstring(Tr(s.status.c_str()));
    if (!s.quota) {
        if (v.checking && (s.status.empty() || s.status == L"Checking…"))
            status = Tr(L"Checking…");
        a.c.Text(status.empty() ? Tr(L"Checking…") : status, D2D1::RectF(10, y + 40, a.fw - 10, y + 95), 13, a.p.sub, bold, 1);
        return;
    }
    const auto now = std::time(nullptr);
    for (int i = 0; i < 2; ++i) {
        const auto& w = i ? s.quota->sevenDay : s.quota->fiveHour;
        const int64_t reset = w ? w->resetsAt / 1000 : 0;
        const float top = y + 34 + 46.f * i;
        const bool expired = reset && reset <= now;
        const int left = !w || expired ? -1 : int(std::lround(100 - w->used));
        // Antigravity's two bars are its Gemini and Claude pools, not time windows.
        const bool pools = provider == Provider::Antigravity;
        const std::wstring label = pools ? std::wstring(i ? L"Claude" : L"Gemini") : DurationLabel(i ? 10080 : 300, false);
        const auto ink = left <= 10 ? a.p.red : left <= 25 ? a.p.orange : accent;
        const auto pct = left < 0 ? L"—" : std::to_wstring(left) + L"%";
        float l = 16, end = right, bar = top + 25;
        if (wide) {
            l += float(i) * a.fw / 2;
            end = l + a.fw / 2 - 32;
            bar = y + 82;
            a.c.Text(label, D2D1::RectF(l, y + 46, end - 64, y + 73), 14, a.p.sub, bold);
            a.c.Text(pct, D2D1::RectF(end - 80, y + 39, end, y + 76), 26, a.p.text, bold, 2);
            if (reset) {
                auto countdown = expired ? std::wstring(Tr(L"Reset pending")) : L"↻  " + DurationLabel((reset - now + 59) / 60, false);
                a.c.Text(countdown, D2D1::RectF(l, y + 95, end, y + 115), 12, a.p.sub);
            }
        } else {
            const auto compact = pools ? (i ? L"C" : L"G") : i ? L"7d" : L"5h";
            a.c.Text(compact, D2D1::RectF(16, top, 37, top + 21), 12, a.p.sub, bold);
            if (reset && !expired) {
                const auto countdown = DurationLabel((reset - now + 59) / 60, false);
                a.c.Text(countdown, D2D1::RectF(37, top, right - 33, top + 21), 10, a.p.sub, bold, 1);
            }
            a.c.Text(pct, D2D1::RectF(right - 56, top, right, top + 21), 16, a.p.text, bold, 2);
        }
        a.c.Fill(D2D1::RectF(l, bar, end, bar + 6), 3, a.p.track);
        if (left > 0)
            a.c.Fill(D2D1::RectF(l, bar, l + (end - l) * float(left) / 100, bar + 6), 3, ink);
    }
    if (!wide && status.empty())
        status = who;
    if (!v.suggestTo.empty() && claude)
        status = TrMessage(L"Switch Claude to {0}", v.suggestLabel);
    a.c.Text(status, D2D1::RectF(10, y + 116, a.fw - 10, y + 137), 11, v.suggestTo.empty() || !claude ? a.p.sub : a.p.orange, bold, 1);
}
} // namespace

void PaintUsageFace(const WidgetFaceArgs& a)
{
    const auto chosen = WidgetOptionValue(a.kind, a.content, L"provider");
    const Provider provider = chosen == L"claude" ? Provider::Claude : chosen == L"antigravity" ? Provider::Antigravity : Provider::Codex;
    // Large cards add Claude below the chosen platform (below Codex when Claude is the one chosen).
    if (a.size != WidgetSize::Large) {
        Section(a, provider, 14);
        return;
    }
    Section(a, provider == Provider::Claude ? Provider::Codex : provider, 14);
    a.c.Fill(D2D1::RectF(16, 171, a.fw - 16, 172), 0, a.p.track);
    Section(a, Provider::Claude, 188);
}
} // namespace vitro
