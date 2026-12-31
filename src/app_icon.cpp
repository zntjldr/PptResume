// app_icon.cpp
#include "app_icon.h"

#include <objbase.h>  // PROPID, required by the MinGW GDI+ headers
#include <gdiplus.h>

using namespace Gdiplus;
using namespace Gdiplus::DllExports;

namespace {

ULONG_PTR g_token = 0;
bool g_started = false;

GpPath* MakeRoundRect(float x, float y, float w, float h, float r) {
    GpPath* p = nullptr;
    GdipCreatePath(FillModeAlternate, &p);
    if (!p) return nullptr;
    const float d = r * 2.0f;
    GdipAddPathArc(p, x, y, d, d, 180.0f, 90.0f);
    GdipAddPathArc(p, x + w - d, y, d, d, 270.0f, 90.0f);
    GdipAddPathArc(p, x + w - d, y + h - d, d, d, 0.0f, 90.0f);
    GdipAddPathArc(p, x, y + h - d, d, d, 90.0f, 90.0f);
    GdipClosePathFigure(p);
    return p;
}

}  // namespace

bool InitIconFactory() {
    if (g_started) return true;
    GdiplusStartupInput input;
    GpStatus st = GdiplusStartup(&g_token, &input, nullptr);
    g_started = (st == Ok);
    return g_started;
}

void ShutdownIconFactory() {
    if (g_started) {
        GdiplusShutdown(g_token);
        g_started = false;
        g_token = 0;
    }
}

HICON CreateSlideAppIcon(int sizePx) {
    if (!g_started) return nullptr;
    if (sizePx < 8) sizePx = 32;
    if (sizePx > 256) sizePx = 256;

    GpBitmap* bmp = nullptr;
    if (GdipCreateBitmapFromScan0(sizePx, sizePx, 0, PixelFormat32bppARGB, nullptr, &bmp) != Ok || !bmp) return nullptr;

    GpGraphics* g = nullptr;
    if (GdipGetImageGraphicsContext(bmp, &g) != Ok || !g) {
        GdipDisposeImage(bmp);
        return nullptr;
    }
    GdipGraphicsClear(g, 0x00000000);
    GdipSetSmoothingMode(g, SmoothingModeAntiAlias);
    GdipSetPixelOffsetMode(g, PixelOffsetModeHighQuality);
    GdipSetCompositingQuality(g, CompositingQualityHighQuality);

    const float k = static_cast<float>(sizePx) / 64.0f;
    auto S = [k](float v) { return v * k; };

    // Background rounded square with a blue diagonal gradient.
    {
        GpPath* p = MakeRoundRect(S(3), S(3), S(58), S(58), S(13.5f));
        GpRectF rect{S(3), S(3), S(58), S(58)};
        GpLineGradient* br = nullptr;
        if (GdipCreateLineBrushFromRect(&rect, 0xFF3B82F6, 0xFF1D4ED8, LinearGradientModeForwardDiagonal, WrapModeTileFlipXY, &br) == Ok && br) {
            GdipFillPath(g, reinterpret_cast<GpBrush*>(br), p);
            GdipDeleteBrush(reinterpret_cast<GpBrush*>(br));
        }
        if (p) GdipDeletePath(p);
    }

    // Back card (semi transparent white) to suggest a stack of slides.
    {
        GpPath* p = MakeRoundRect(S(19), S(24), S(33), S(22), S(4.5f));
        GpSolidFill* br = nullptr;
        if (GdipCreateSolidFill(0x66FFFFFF, &br) == Ok && br) {
            GdipFillPath(g, reinterpret_cast<GpBrush*>(br), p);
            GdipDeleteBrush(reinterpret_cast<GpBrush*>(br));
        }
        if (p) GdipDeletePath(p);
    }

    // Front slide card.
    {
        GpPath* p = MakeRoundRect(S(12), S(14), S(36), S(25), S(5));
        GpSolidFill* br = nullptr;
        if (GdipCreateSolidFill(0xFFFFFFFF, &br) == Ok && br) {
            GdipFillPath(g, reinterpret_cast<GpBrush*>(br), p);
            GdipDeleteBrush(reinterpret_cast<GpBrush*>(br));
        }
        if (p) GdipDeletePath(p);
    }

    // Play triangle inside the front card.
    {
        GpPointF tri[3] = {{S(26.5f), S(20.0f)}, {S(37.5f), S(26.5f)}, {S(26.5f), S(33.0f)}};
        GpSolidFill* br = nullptr;
        if (GdipCreateSolidFill(0xFF1D4ED8, &br) == Ok && br) {
            GdipFillPolygon(g, reinterpret_cast<GpBrush*>(br), tri, 3, FillModeAlternate);
            GdipDeleteBrush(reinterpret_cast<GpBrush*>(br));
        }
    }

    GdipDeleteGraphics(g);
    HICON hicon = nullptr;
    GdipCreateHICONFromBitmap(bmp, &hicon);
    GdipDisposeImage(bmp);
    return hicon;
}
