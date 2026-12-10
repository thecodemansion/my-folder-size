// Mapa del disco: treemap squarified con relieve de almohadilla, ruta de navegación y leyenda.
#include "ui.h"
#include <windowsx.h>
#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace {

const wchar_t* kMapClass = L"MyFolderSizeMap";
constexpr uint32_t kBgPixel = 0x26303b;  // #26303b en formato 0x00RRGGBB del DIB
constexpr double kHeight = 0.38, kScale = 0.91, kAmbient = 0.15, kBright = 1.12;
const double kLx = -1 / std::sqrt(102.0), kLy = -1 / std::sqrt(102.0), kLz = 10 / std::sqrt(102.0);

struct Hit {
    uint32_t node;
    float x, y, w, h;
    uint16_t depth;
};
struct Label {
    RECT pill;
    std::wstring text;
};
struct Leg {
    RECT sw, tr;
    std::wstring text;
    COLORREF c;
    bool hatch;
};
struct Seg {
    RECT rc;
    uint32_t node;
};

struct MapState {
    HWND hwnd{}, tip{};
    uint32_t zoom = 0;
    std::vector<Hit> hits;
    std::unordered_map<uint32_t, int> rectOf;
    std::vector<int> labelHits;
    std::vector<Label> labels;
    std::unordered_map<uint32_t, COLORREF> dom;
    HDC dibDC{};
    HBITMAP dib{}, oldBmp{};
    uint32_t* bits{};
    int bw = 0, bh = 0;
    bool dirty = true;
    int hover = -1;
    std::vector<Seg> segs;
    RECT up{};
    bool upHot = false;
    int segHot = -1;
    bool tracking = false;
    std::vector<Leg> legend;
    int legendH = 0;
    wchar_t tipBuf[1024]{};
    HDC whiteDC{};
} M;

int CrumbH() { return S(39); }

const Tree& T() { return *g.tree; }

bool CanOpen(uint32_t i) {
    const Node& n = T().nodes[i];
    return n.isDir() && n.count > 0 && !(n.flags & (NF_LINK | NF_DENIED));
}

bool SortedByMetric() { return !g.sortAsc && (g.sortKey == SortKey::Size || g.sortKey == SortKey::Alloc || g.sortKey == SortKey::Pct); }

COLORREF DomColor(uint32_t start) {
    if (auto it = M.dom.find(start); it != M.dom.end()) return it->second;
    const Tree& t = T();
    uint32_t q = start;
    COLORREF res = CatColor(Cat::Other);
    for (int guard = 0; guard < 512; ++guard) {
        const Node& n = t.nodes[q];
        if (n.flags & NF_UNACC) {
            res = RGB(0xa5, 0xa5, 0xa5);
            break;
        }
        if (!n.isDir()) {
            res = CatColor(t.CatOf(q));
            break;
        }
        if (n.flags & NF_DENIED) {
            res = CatColor(Cat::Sys);
            break;
        }
        if (n.count == 0) break;
        auto kids = t.Children(q);
        uint32_t best = kids[0];
        if (!SortedByMetric())
            for (uint32_t k : kids)
                if (Metric(t.nodes[k]) > Metric(t.nodes[best])) best = k;
        q = best;
    }
    M.dom[start] = res;
    return res;
}

void AddRidge(float x, float y, float w, float h, double* s, double hgt) {
    if (w > 0) {
        const double wf = 4 * hgt / w;
        s[2] += wf * (2.0 * x + w);
        s[0] -= wf;
    }
    if (h > 0) {
        const double hf = 4 * hgt / h;
        s[3] += hf * (2.0 * y + h);
        s[1] -= hf;
    }
}

void RenderLeaf(uint32_t nd, float x, float y, float w, float h, const double* s) {
    const int x0 = std::max(0, (int)std::lround(x)), x1 = std::min(M.bw, (int)std::lround(x + w));
    const int y0 = std::max(0, (int)std::lround(y)), y1 = std::min(M.bh, (int)std::lround(y + h));
    if (x1 <= x0 || y1 <= y0) return;
    const Node& n = T().nodes[nd];
    if (n.flags & NF_UNACC) {
        const int per = std::max(6, S(8)), line = std::max(1, S(1));
        for (int iy = y0; iy < y1; ++iy) {
            uint32_t* p = M.bits + (size_t)iy * M.bw;
            for (int ix = x0; ix < x1; ++ix) p[ix] = ((ix + iy) % per) < line ? 0xa5a5a5 : 0xe9e9e9;
        }
        return;
    }
    const COLORREF c = DomColor(nd);
    const double r0 = GetRValue(c), g0 = GetGValue(c), b0 = GetBValue(c);
    for (int iy = y0; iy < y1; ++iy) {
        uint32_t* p = M.bits + (size_t)iy * M.bw;
        const double ny = -(2 * s[1] * (iy + 0.5) + s[3]);
        for (int ix = x0; ix < x1; ++ix) {
            const double nx = -(2 * s[0] * (ix + 0.5) + s[2]);
            double cosa = (nx * kLx + ny * kLy + kLz) / std::sqrt(nx * nx + ny * ny + 1.0);
            if (cosa > 1) cosa = 1;
            double v = (1 - kAmbient) * cosa;
            if (v < 0) v = 0;
            v = (v + kAmbient) * kBright;
            const uint32_t r = (uint32_t)std::min(255.0, r0 * v), gg = (uint32_t)std::min(255.0, g0 * v),
                           b = (uint32_t)std::min(255.0, b0 * v);
            p[ix] = (r << 16) | (gg << 8) | b;
        }
    }
}

void Lay(uint32_t nd, float x, float y, float w, float h, int depth, const double* surf, double hgt);

void Squarify(std::vector<uint32_t>& items, float x, float y, float w, float h, double tot, int depth, const double* s, double hgt) {
    struct Out {
        uint32_t node;
        float x, y, w, h;
    };
    std::vector<Out> out;
    out.reserve(items.size());
    const Tree& t = T();
    size_t i = 0;
    double rem = tot;
    while (i < items.size() && w > 0 && h > 0 && rem > 0) {
        const double scale = double(w) * h / rem, side = std::min(w, h);
        const double big = Metric(t.nodes[items[i]]) * scale;
        size_t j = i;
        double sum = 0, worst = 1e300, rowTot = 0;
        while (j < items.size()) {
            const double v = Metric(t.nodes[items[j]]) * scale, s2 = sum + v;
            const double wr = std::max(side * side * big / (s2 * s2), (s2 * s2) / (side * side * v));
            if (j > i && wr > worst) break;
            worst = wr;
            sum = s2;
            rowTot += Metric(t.nodes[items[j]]);
            ++j;
        }
        if (w >= h) {
            const double cw = sum / h;
            double yy = y;
            for (size_t k = i; k < j; ++k) {
                const double hh = Metric(t.nodes[items[k]]) * scale / cw;
                out.push_back({items[k], x, (float)yy, (float)cw, (float)hh});
                yy += hh;
            }
            x += (float)cw;
            w -= (float)cw;
        } else {
            const double rh = sum / w;
            double xx = x;
            for (size_t k = i; k < j; ++k) {
                const double ww = Metric(t.nodes[items[k]]) * scale / rh;
                out.push_back({items[k], (float)xx, y, (float)ww, (float)rh});
                xx += ww;
            }
            y += (float)rh;
            h -= (float)rh;
        }
        rem -= rowTot;
        i = j;
    }
    for (const Out& o : out) Lay(o.node, o.x, o.y, o.w, o.h, depth, s, hgt);
}

void Lay(uint32_t nd, float x, float y, float w, float h, int depth, const double* surf, double hgt) {
    const int idx = (int)M.hits.size();
    M.hits.push_back({nd, x, y, w, h, (uint16_t)depth});
    M.rectOf[nd] = idx;
    if (depth == 1 && w > S(80) && h > S(28)) M.labelHits.push_back(idx);
    double s[4] = {surf[0], surf[1], surf[2], surf[3]};
    AddRidge(x, y, w, h, s, hgt);
    const Tree& t = T();
    const Node& n = t.nodes[nd];
    if (CanOpen(nd) && w >= 3 && h >= 3 && depth < 250) {
        std::vector<uint32_t> kids;
        kids.reserve(n.count);
        for (uint32_t k : t.Children(nd))
            if (Metric(t.nodes[k]) > 0) kids.push_back(k);
        if (!SortedByMetric())
            std::sort(kids.begin(), kids.end(), [&](uint32_t a, uint32_t b) { return Metric(t.nodes[a]) > Metric(t.nodes[b]); });
        double tot = 0;
        for (uint32_t k : kids) tot += (double)Metric(t.nodes[k]);
        if (!kids.empty() && tot > 0) {
            const float pd = depth > 0 && w > 10 && h > 10 ? 1.f : 0.f;
            const float ix = x + pd, iy = y + pd, iw = w - 2 * pd, ih = h - 2 * pd;
            // Lo que no llega a medio píxel no se reparte: el resto se escala para llenar el hueco
            const double area = double(iw) * ih;
            size_t keep = kids.size();
            for (size_t k = 0; k < kids.size(); ++k)
                if (Metric(t.nodes[kids[k]]) / tot * area < 0.5) {
                    keep = std::max<size_t>(1, k);
                    break;
                }
            if (keep < kids.size()) {
                kids.resize(keep);
                tot = 0;
                for (uint32_t k : kids) tot += (double)Metric(t.nodes[k]);
            }
            Squarify(kids, ix, iy, iw, ih, tot, depth + 1, s, hgt * kScale);
            return;
        }
    }
    RenderLeaf(nd, x, y, w, h, s);
}

void EnsureDib(int w, int h) {
    if (w == M.bw && h == M.bh && M.dib) return;
    if (!M.dibDC) M.dibDC = CreateCompatibleDC(nullptr);
    if (M.dib) {
        SelectObject(M.dibDC, M.oldBmp);
        DeleteObject(M.dib);
        M.dib = nullptr;
    }
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = std::max(1, w);
    bi.bmiHeader.biHeight = -std::max(1, h);
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    M.dib = CreateDIBSection(nullptr, &bi, DIB_RGB_COLORS, (void**)&M.bits, nullptr, 0);
    M.oldBmp = (HBITMAP)SelectObject(M.dibDC, M.dib);
    M.bw = std::max(1, w);
    M.bh = std::max(1, h);
}

void Render(int w, int h) {
    GdiFlush();
    EnsureDib(w, h);
    std::fill(M.bits, M.bits + (size_t)M.bw * M.bh, kBgPixel);
    M.hits.clear();
    M.rectOf.clear();
    M.labelHits.clear();
    M.labels.clear();
    M.dom.clear();
    M.dirty = false;
    if (!g.tree || !Live(M.zoom) || Metric(T().nodes[M.zoom]) == 0) return;
    const double s[4] = {0, 0, 0, 0};
    Lay(M.zoom, 0, 0, (float)M.bw, (float)M.bh, 0, s, kHeight);

    // Etiquetas de primer nivel sobre una píldora oscura
    HGDIOBJ of = SelectObject(M.dibDC, g.fontBold);
    for (int idx : M.labelHits) {
        const Hit& ht = M.hits[idx];
        const int maxW = (int)ht.w - S(20);
        const std::wstring name = DisplayName(ht.node);
        std::wstring text = name + L"   " + FmtSize(Metric(T().nodes[ht.node]));
        SIZE sz{};
        GetTextExtentPoint32W(M.dibDC, text.c_str(), (int)text.size(), &sz);
        if (sz.cx > maxW) {
            text = name;
            GetTextExtentPoint32W(M.dibDC, text.c_str(), (int)text.size(), &sz);
            while (text.size() > 2 && sz.cx > maxW) {
                text.erase(text.size() - (text.back() == L'…' ? 2 : 1));
                text += L'…';
                GetTextExtentPoint32W(M.dibDC, text.c_str(), (int)text.size(), &sz);
            }
        }
        if (text.size() < 3 || sz.cx > maxW) continue;
        const int px = (int)std::lround(ht.x) + S(4), py = (int)std::lround(ht.y) + S(4);
        const int pl = px, pt = py, pr = std::min(px + (int)sz.cx + S(12), M.bw), pb = std::min(py + S(21), M.bh);
        RECT pill = {pl, pt, pr, pb};
        const int rad = S(4);
        for (int iy = pt; iy < pb; ++iy) {
            uint32_t* p = M.bits + (size_t)iy * M.bw;
            for (int ix = pl; ix < pr; ++ix) {
                const int dx = std::max({0, pl + rad - ix, ix - (pr - 1 - rad)});
                const int dy = std::max({0, pt + rad - iy, iy - (pb - 1 - rad)});
                if (dx * dx + dy * dy > rad * rad) continue;
                const uint32_t v = p[ix];
                const uint32_t r = (((v >> 16) & 255) * 26 + 16 * 74) / 100, gg = (((v >> 8) & 255) * 26 + 20 * 74) / 100,
                               b = ((v & 255) * 26 + 26 * 74) / 100;
                p[ix] = (r << 16) | (gg << 8) | b;
            }
        }
        M.labels.push_back({pill, text});
    }
    SetBkMode(M.dibDC, TRANSPARENT);
    SetTextColor(M.dibDC, RGB(255, 255, 255));
    for (Label& l : M.labels) {
        RECT r = l.pill;
        r.left += S(6);
        DrawTextW(M.dibDC, l.text.c_str(), (int)l.text.size(), &r, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    }
    SelectObject(M.dibDC, of);
}

void HatchRect(HDC dc, const RECT& r) {
    Fill(dc, r, RGB(0xe9, 0xe9, 0xe9));
    HRGN rg = CreateRectRgnIndirect(&r);
    SelectClipRgn(dc, rg);
    HPEN pen = CreatePen(PS_SOLID, 1, RGB(0xa5, 0xa5, 0xa5));
    HGDIOBJ op = SelectObject(dc, pen);
    const int sz = r.bottom - r.top;
    for (int k = -sz; k < r.right - r.left; k += std::max(3, S(4))) {
        MoveToEx(dc, r.left + k, r.bottom, nullptr);
        LineTo(dc, r.left + k + sz, r.top);
    }
    SelectObject(dc, op);
    DeleteObject(pen);
    SelectClipRgn(dc, nullptr);
    DeleteObject(rg);
}

void LayoutLegend() {
    M.legend.clear();
    M.legendH = 0;
    if (!g.tree || !M.hwnd) return;
    RECT rc;
    GetClientRect(M.hwnd, &rc);
    double tot[(int)Cat::Count] = {};
    for (const ExtStat& s : g.types) tot[(int)g.tree->extCats[s.ext]] += (double)s.size;
    std::vector<int> cats;
    for (int c = 0; c < (int)Cat::Count; ++c)
        if (tot[c] > 0) cats.push_back(c);
    std::sort(cats.begin(), cats.end(), [&](int a, int b) { return tot[a] > tot[b]; });
    HDC dc = GetDC(M.hwnd);
    int x = S(10), y = S(6);
    const int lineH = S(20);
    auto add = [&](const std::wstring& text, COLORREF c, bool hatch) {
        const int tw = TextWidth(dc, text, g.font);
        const int itemW = S(16) + tw;
        if (x + itemW > rc.right - S(10) && x > S(10)) {
            x = S(10);
            y += lineH;
        }
        Leg l;
        l.sw = {x, y + (lineH - S(11)) / 2, x + S(11), y + (lineH - S(11)) / 2 + S(11)};
        l.tr = {x + S(16), y, x + S(16) + tw + S(2), y + lineH};
        l.text = text;
        l.c = c;
        l.hatch = hatch;
        M.legend.push_back(l);
        x += itemW + S(14);
    };
    for (int c : cats) add(CatName((Cat)c), CatColor((Cat)c), false);
    if (Live(g.tree->unacc) && g.tree->nodes[g.tree->unacc].size) add(L"Sin contabilizar", 0, true);
    ReleaseDC(M.hwnd, dc);
    M.legendH = y + lineH + S(6);
}

RECT MapArea() {
    RECT rc;
    GetClientRect(M.hwnd, &rc);
    return {0, CrumbH(), rc.right, std::max<LONG>(CrumbH(), rc.bottom - M.legendH)};
}

int HitAt(int x, int y) {
    for (int i = (int)M.hits.size() - 1; i >= 0; --i) {
        const Hit& h = M.hits[i];
        if (x >= h.x && x < h.x + h.w && y >= h.y && y < h.y + h.h) return i;
    }
    return -1;
}

RECT HitRect(int idx) {
    const Hit& h = M.hits[idx];
    const int y0 = CrumbH();
    return {(LONG)std::lround(h.x), y0 + (LONG)std::lround(h.y), (LONG)std::lround(h.x + h.w), y0 + (LONG)std::lround(h.y + h.h)};
}

void PaintCrumb(HDC dc, int W) {
    Fill(dc, {0, 0, W, CrumbH()}, RGB(255, 255, 255));
    Fill(dc, {0, CrumbH() - 1, W, CrumbH()}, kLine);
    M.segs.clear();
    const bool can = g.tree && M.zoom != 0 && Live(M.zoom);
    const int bh = S(26), by = (CrumbH() - bh) / 2;
    const int upW = TextWidth(dc, L"Subir", g.font) + S(36);
    M.up = {S(8), by, S(8) + upW, by + bh};
    {
        HBRUSH br = CreateSolidBrush(!can ? RGB(0xf7, 0xf7, 0xf7) : M.upHot ? RGB(0xf6, 0xf6, 0xf6) : RGB(0xfd, 0xfd, 0xfd));
        HPEN pen = CreatePen(PS_SOLID, 1, can ? RGB(0xd1, 0xd1, 0xd1) : RGB(0xe0, 0xe0, 0xe0));
        HGDIOBJ ob = SelectObject(dc, br), op = SelectObject(dc, pen);
        RoundRect(dc, M.up.left, M.up.top, M.up.right, M.up.bottom, S(6), S(6));
        SelectObject(dc, ob);
        SelectObject(dc, op);
        DeleteObject(br);
        DeleteObject(pen);
        const COLORREF fg = can ? kInk : RGB(0xa3, 0xa3, 0xa3);
        PaintText(dc, L"\xE74A", {M.up.left + S(8), M.up.top, M.up.left + S(22), M.up.bottom}, DT_CENTER | DT_VCENTER | DT_SINGLELINE, fg, g.fontIcon);
        PaintText(dc, L"Subir", {M.up.left + S(26), M.up.top, M.up.right, M.up.bottom}, DT_LEFT | DT_VCENTER | DT_SINGLELINE, fg, g.font);
    }
    if (!g.tree || !Live(M.zoom)) return;
    std::vector<uint32_t> chain;
    for (uint32_t q = M.zoom; q != NONE; q = T().nodes[q].parent) chain.push_back(q);
    std::reverse(chain.begin(), chain.end());
    const int sepW = TextWidth(dc, L"  ›  ", g.font);
    auto width = [&](const std::vector<uint32_t>& c, bool ell) {
        int w = 0;
        for (size_t k = 0; k < c.size(); ++k)
            w += TextWidth(dc, DisplayName(c[k]), k + 1 == c.size() ? g.fontBold : g.font) + (k ? sepW : 0);
        return w + (ell ? TextWidth(dc, L"…", g.font) + sepW : 0);
    };
    const int avail = W - M.up.right - S(20);
    bool ell = false;
    while (chain.size() > 2 && width(chain, ell) > avail) {
        chain.erase(chain.begin() + 1);
        ell = true;
    }
    int x = M.up.right + S(10);
    for (size_t k = 0; k < chain.size(); ++k) {
        if (k) {
            PaintText(dc, L"  ›  ", {x, 0, x + sepW, CrumbH()}, DT_LEFT | DT_VCENTER | DT_SINGLELINE, RGB(0x9a, 0x9a, 0x9a), g.font);
            x += sepW;
        }
        if (k == 1 && ell) {
            const int ew = TextWidth(dc, L"…", g.font);
            PaintText(dc, L"…", {x, 0, x + ew, CrumbH()}, DT_LEFT | DT_VCENTER | DT_SINGLELINE, kSub, g.font);
            x += ew;
            PaintText(dc, L"  ›  ", {x, 0, x + sepW, CrumbH()}, DT_LEFT | DT_VCENTER | DT_SINGLELINE, RGB(0x9a, 0x9a, 0x9a), g.font);
            x += sepW;
        }
        const bool last = k + 1 == chain.size();
        const std::wstring name = DisplayName(chain[k]);
        const int tw = std::min(TextWidth(dc, name, last ? g.fontBold : g.font), std::max(S(30), W - x - S(8)));
        RECT r = {x, by, x + tw, by + bh};
        if (!last && (int)M.segs.size() == M.segHot) Fill(dc, {r.left - S(3), r.top, r.right + S(3), r.bottom}, kHover);
        PaintText(dc, name, r, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS, last ? kInk : kAccent, last ? g.fontBold : g.font);
        if (!last) M.segs.push_back({r, chain[k]});
        x += tw;
    }
}

void PaintMap(HDC dc, const RECT& area) {
    const int w = area.right - area.left, h = area.bottom - area.top;
    if (w <= 0 || h <= 0) return;
    if (M.dirty || w != M.bw || h != M.bh) Render(w, h);
    BitBlt(dc, area.left, area.top, w, h, M.dibDC, 0, 0, SRCCOPY);
    if (M.hover >= 0 && M.hover < (int)M.hits.size()) {
        RECT r = HitRect(M.hover);
        BLENDFUNCTION bf{AC_SRC_OVER, 0, 77, 0};
        if (r.right > r.left && r.bottom > r.top) AlphaBlend(dc, r.left, r.top, r.right - r.left, r.bottom - r.top, M.whiteDC, 0, 0, 1, 1, bf);
    }
    if (Live(g.sel) && g.sel != M.zoom && T().IsUnder(g.sel, M.zoom)) {
        uint32_t q = g.sel;
        while (q != NONE && !M.rectOf.count(q)) q = T().nodes[q].parent;
        if (q != NONE && q != M.zoom) {
            RECT r = HitRect(M.rectOf[q]);
            if (r.right - r.left >= 2 && r.bottom - r.top >= 2) {
                Frame(dc, r, RGB(0, 0, 0));
                RECT in = {r.left + 1, r.top + 1, r.right - 1, r.bottom - 1};
                if (in.right > in.left && in.bottom > in.top) Frame(dc, in, RGB(255, 255, 255));
                RECT in2 = {in.left + 1, in.top + 1, in.right - 1, in.bottom - 1};
                if (in2.right > in2.left && in2.bottom > in2.top) Frame(dc, in2, RGB(255, 255, 255));
            }
        }
    }
}

void PaintLegend(HDC dc, int W, int H) {
    const int top = H - M.legendH;
    Fill(dc, {0, top, W, H}, RGB(255, 255, 255));
    Fill(dc, {0, top, W, top + 1}, kLine);
    for (const Leg& l : M.legend) {
        RECT sw = {l.sw.left, l.sw.top + top, l.sw.right, l.sw.bottom + top};
        if (l.hatch) HatchRect(dc, sw);
        else Fill(dc, sw, l.c);
        PaintText(dc, l.text, {l.tr.left, l.tr.top + top, l.tr.right, l.tr.bottom + top}, DT_LEFT | DT_VCENTER | DT_SINGLELINE, kSub, g.font);
    }
}

void HideTip() {
    TOOLINFOW ti{sizeof(ti)};
    ti.hwnd = M.hwnd;
    ti.uId = 1;
    SendMessageW(M.tip, TTM_TRACKACTIVATE, FALSE, (LPARAM)&ti);
}

void ShowTipFor(int idx, POINT screen) {
    if (idx < 0) {
        HideTip();
        return;
    }
    const Tree& t = T();
    const uint32_t nd = M.hits[idx].node;
    const Node& n = t.nodes[nd];
    std::wstring title, body;
    if (n.flags & NF_UNACC) {
        title = L"Espacio no contabilizado";
        body = FmtSize(n.alloc) + L"\nInstantáneas de volumen, metadatos de NTFS y carpetas sin acceso.";
    } else {
        title = DisplayName(nd);
        if (title.size() > 90) title = title.substr(0, 89) + L"…";
        if (n.parent != NONE) body = t.Path(n.parent) + L"\n";
        body += FmtSize(n.size) + L", en disco " + FmtSize(n.alloc) + L"\n";
        const uint64_t zm = Metric(t.nodes[M.zoom]);
        body += FmtPct(zm ? double(Metric(n)) / double(zm) : 0.0) + L" de " + DisplayName(M.zoom);
        if (n.isDir()) body += L", " + FmtNum(n.files) + L" ficheros";
    }
    wcsncpy_s(M.tipBuf, body.c_str(), _TRUNCATE);
    TOOLINFOW ti{sizeof(ti)};
    ti.hwnd = M.hwnd;
    ti.uId = 1;
    ti.lpszText = M.tipBuf;
    SendMessageW(M.tip, TTM_SETTITLEW, TTI_NONE, (LPARAM)title.c_str());
    SendMessageW(M.tip, TTM_UPDATETIPTEXTW, 0, (LPARAM)&ti);
    const LRESULT sz = SendMessageW(M.tip, TTM_GETBUBBLESIZE, 0, (LPARAM)&ti);
    const int tw = LOWORD(sz), th = HIWORD(sz);
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(MonitorFromPoint(screen, MONITOR_DEFAULTTONEAREST), &mi);
    int x = screen.x + S(14), y = screen.y + S(18);
    if (x + tw > mi.rcWork.right - S(8)) x = std::max<int>(mi.rcWork.left, screen.x - tw - S(10));
    if (y + th > mi.rcWork.bottom - S(8)) y = std::max<int>(mi.rcWork.top, screen.y - th - S(10));
    SendMessageW(M.tip, TTM_TRACKPOSITION, 0, MAKELPARAM(x, y));
    SendMessageW(M.tip, TTM_TRACKACTIVATE, TRUE, (LPARAM)&ti);
}

void SetHover(int idx) {
    if (idx == M.hover) return;
    M.hover = idx;
    RECT a = MapArea();
    InvalidateRect(M.hwnd, &a, FALSE);
}

void ZoomUp() {
    if (!g.tree || M.zoom == 0 || !Live(M.zoom)) return;
    MapZoomTo(T().nodes[M.zoom].parent);
}

LRESULT CALLBACK MapProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    switch (m) {
        case WM_ERASEBKGND: return 1;
        case WM_SIZE:
            LayoutLegend();
            M.dirty = true;
            InvalidateRect(h, nullptr, FALSE);
            return 0;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC wdc = BeginPaint(h, &ps);
            RECT rc;
            GetClientRect(h, &rc);
            HDC dc = CreateCompatibleDC(wdc);
            HBITMAP bm = CreateCompatibleBitmap(wdc, std::max(1L, rc.right), std::max(1L, rc.bottom));
            HGDIOBJ ob = SelectObject(dc, bm);
            Fill(dc, rc, RGB(0x26, 0x30, 0x3b));
            PaintCrumb(dc, rc.right);
            PaintMap(dc, MapArea());
            if (M.legendH) PaintLegend(dc, rc.right, rc.bottom);
            BitBlt(wdc, 0, 0, rc.right, rc.bottom, dc, 0, 0, SRCCOPY);
            SelectObject(dc, ob);
            DeleteObject(bm);
            DeleteDC(dc);
            EndPaint(h, &ps);
            return 0;
        }
        case WM_MOUSEMOVE: {
            if (!M.tracking) {
                TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, h, 0};
                TrackMouseEvent(&tme);
                M.tracking = true;
            }
            POINT pt = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            const bool upHot = PtInRect(&M.up, pt) != FALSE;
            int segHot = -1;
            for (size_t k = 0; k < M.segs.size(); ++k)
                if (PtInRect(&M.segs[k].rc, pt)) segHot = (int)k;
            if (upHot != M.upHot || segHot != M.segHot) {
                M.upHot = upHot;
                M.segHot = segHot;
                RECT cr = {0, 0, 32000, CrumbH()};
                InvalidateRect(h, &cr, FALSE);
            }
            RECT a = MapArea();
            int idx = -1;
            if (g.tree && PtInRect(&a, pt)) idx = HitAt(pt.x - a.left, pt.y - a.top);
            SetHover(idx);
            POINT sp = pt;
            ClientToScreen(h, &sp);
            ShowTipFor(idx, sp);
            return 0;
        }
        case WM_MOUSELEAVE:
            M.tracking = false;
            M.upHot = false;
            M.segHot = -1;
            SetHover(-1);
            HideTip();
            InvalidateRect(h, nullptr, FALSE);
            return 0;
        case WM_SETCURSOR:
            if (LOWORD(lp) == HTCLIENT && (M.segHot >= 0 || M.upHot)) {
                SetCursor(LoadCursorW(nullptr, IDC_HAND));
                return TRUE;
            }
            break;
        case WM_LBUTTONDOWN: {
            SetFocus(h);
            POINT pt = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            if (PtInRect(&M.up, pt)) {
                ZoomUp();
                return 0;
            }
            for (const Seg& s : M.segs)
                if (PtInRect(&s.rc, pt)) {
                    MapZoomTo(s.node);
                    return 0;
                }
            if (M.hover >= 0 && M.hover < (int)M.hits.size()) SelectNode(M.hits[M.hover].node, true);
            return 0;
        }
        case WM_LBUTTONDBLCLK: {
            if (!g.tree || M.hover < 0 || M.hover >= (int)M.hits.size()) return 0;
            uint32_t q = M.hits[M.hover].node;
            while (q != NONE && q != M.zoom && T().nodes[q].parent != M.zoom) q = T().nodes[q].parent;
            if (q != NONE && q != M.zoom && CanOpen(q)) MapZoomTo(q);
            return 0;
        }
        case WM_RBUTTONUP: {
            if (!g.tree || M.hover < 0 || M.hover >= (int)M.hits.size()) return 0;
            const uint32_t nd = M.hits[M.hover].node;
            HideTip();
            SelectNode(nd, true);
            POINT sp = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            ClientToScreen(h, &sp);
            ShowNodeMenu(nd, sp);
            return 0;
        }
        case WM_CONTEXTMENU:
            if (GET_X_LPARAM(lp) == -1 && Live(g.sel)) {
                RECT rc;
                GetWindowRect(h, &rc);
                ShowNodeMenu(g.sel, {(rc.left + rc.right) / 2, (rc.top + rc.bottom) / 2});
            }
            return 0;
        case WM_KEYDOWN:
            if (wp == VK_BACK) ZoomUp();
            else if (wp == VK_RETURN && Live(g.sel) && g.sel != M.zoom) MapZoomTo(g.sel);
            return 0;
        case WM_GETDLGCODE:
            // Intro hace zoom en lo seleccionado: sin DLGC_WANTMESSAGE, IsDialogMessage se la queda y no llega
            if (lp && ((const MSG*)lp)->message == WM_KEYDOWN && ((const MSG*)lp)->wParam == VK_RETURN)
                return DLGC_WANTCHARS | DLGC_WANTARROWS | DLGC_WANTMESSAGE;
            return DLGC_WANTCHARS | DLGC_WANTARROWS;
        case WM_SETFOCUS:
        case WM_KILLFOCUS:
            return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

}  // namespace

void MapRegister(HINSTANCE inst) {
    WNDCLASSEXW wc{sizeof(wc)};
    wc.style = CS_DBLCLKS;
    wc.lpfnWndProc = MapProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kMapClass;
    RegisterClassExW(&wc);
}

HWND MapCreate(HWND parent) {
    M.hwnd = CreateWindowExW(0, kMapClass, nullptr, WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_CLIPSIBLINGS, 0, 0, 100, 100, parent,
                             (HMENU)(INT_PTR)ID_MAP, g.inst, nullptr);
    M.tip = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_NOPREFIX | TTS_ALWAYSTIP, 0, 0, 0, 0, M.hwnd,
                            nullptr, g.inst, nullptr);
    TOOLINFOW ti{sizeof(ti)};
    ti.uFlags = TTF_TRACK | TTF_ABSOLUTE;
    ti.hwnd = M.hwnd;
    ti.uId = 1;
    ti.lpszText = M.tipBuf;
    SendMessageW(M.tip, TTM_ADDTOOLW, 0, (LPARAM)&ti);
    SendMessageW(M.tip, TTM_SETMAXTIPWIDTH, 0, S(440));
    // Un píxel blanco para la superposición semitransparente al pasar el ratón
    M.whiteDC = CreateCompatibleDC(nullptr);
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = 1;
    bi.bmiHeader.biHeight = 1;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    uint32_t* px = nullptr;
    HBITMAP wb = CreateDIBSection(nullptr, &bi, DIB_RGB_COLORS, (void**)&px, nullptr, 0);
    if (px) *px = 0x00ffffff;
    SelectObject(M.whiteDC, wb);
    return M.hwnd;
}

void MapReset() {
    M.zoom = 0;
    M.hover = -1;
    M.dirty = true;
    LayoutLegend();
    InvalidateRect(M.hwnd, nullptr, FALSE);
}

void MapRefresh() {
    if (g.tree) {
        while (M.zoom != NONE && !Live(M.zoom)) M.zoom = T().nodes[M.zoom].parent;
        if (M.zoom == NONE) M.zoom = 0;
    }
    M.hover = -1;
    M.dirty = true;
    LayoutLegend();
    InvalidateRect(M.hwnd, nullptr, FALSE);
}

void MapSelChanged() {
    if (M.hwnd) {
        RECT a = MapArea();
        InvalidateRect(M.hwnd, &a, FALSE);
    }
}

void MapZoomTo(uint32_t node) {
    if (!Live(node)) return;
    if (!CanOpen(node) && T().nodes[node].parent != NONE) node = T().nodes[node].parent;
    if (node == M.zoom) return;
    M.zoom = node;
    M.hover = -1;
    M.dirty = true;
    HideTip();
    InvalidateRect(M.hwnd, nullptr, FALSE);
}

void MapDpiChanged() {
    SendMessageW(M.tip, TTM_SETMAXTIPWIDTH, 0, S(440));
    M.dirty = true;
    LayoutLegend();
}
