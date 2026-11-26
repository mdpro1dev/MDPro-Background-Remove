#include <windows.h>
#include <gdiplus.h>
#include <commdlg.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <stdio.h>
#include <math.h>
#include <vector>
#include <string>

using namespace Gdiplus;

#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif

#define ID_BTN_SELECT    101
#define ID_BTN_SAVE      102
#define ID_BTN_COMPARE   103

HBRUSH hBrushBg = CreateSolidBrush(RGB(18, 20, 25));
HFONT hFontTitle, hFontSub, hFontBtn;
HWND hStatusLabel;

Bitmap* g_SourceBitmap = NULL;
Bitmap* g_PreviewBitmap = NULL;

BYTE g_TargetR = 0, g_TargetG = 0, g_TargetB = 0;
bool g_HasPickedColor = false;
int g_Tolerance = 45;
int g_MaxTolerance = 440;

bool g_IsDraggingSlider = false;
bool g_IsComparing = false;
int g_HoverBtn = 0;
Rect g_PreviewBox(28, 20, 444, 270);
Rect g_ImageDrawRect(0, 0, 0, 0);
Rect g_SliderRect(145, 306, 265, 22);

int GetEncoderClsid(const WCHAR* format, CLSID* pClsid) {
    UINT num = 0, size = 0;
    GetImageEncodersSize(&num, &size);
    if (size == 0) return -1;
    ImageCodecInfo* pImageCodecInfo = (ImageCodecInfo*)(malloc(size));
    if (!pImageCodecInfo) return -1;
    GetImageEncoders(num, size, pImageCodecInfo);
    for (UINT j = 0; j < num; ++j) {
        if (wcscmp(pImageCodecInfo[j].MimeType, format) == 0) {
            *pClsid = pImageCodecInfo[j].Clsid;
            free(pImageCodecInfo);
            return j;
        }
    }
    free(pImageCodecInfo);
    return -1;
}

void ReprocessFromMemory(HWND hwnd) {
    if (!g_SourceBitmap) return;

    UINT width = g_SourceBitmap->GetWidth();
    UINT height = g_SourceBitmap->GetHeight();

    if (!g_PreviewBitmap || g_PreviewBitmap->GetWidth() != width || g_PreviewBitmap->GetHeight() != height) {
        if (g_PreviewBitmap) delete g_PreviewBitmap;
        g_PreviewBitmap = new Bitmap(width, height, PixelFormat32bppARGB);
    }

    Rect rect(0, 0, width, height);
    BitmapData srcData, dstData;

    if (g_SourceBitmap->LockBits(&rect, ImageLockModeRead, PixelFormat32bppARGB, &srcData) != Ok) return;
    if (g_PreviewBitmap->LockBits(&rect, ImageLockModeWrite, PixelFormat32bppARGB, &dstData) != Ok) {
        g_SourceBitmap->UnlockBits(&srcData);
        return;
    }

    BYTE* srcPtr = (BYTE*)srcData.Scan0;
    BYTE* dstPtr = (BYTE*)dstData.Scan0;

    if (!g_HasPickedColor) {
        g_TargetB = srcPtr[0];
        g_TargetG = srcPtr[1];
        g_TargetR = srcPtr[2];
    }

    float tolerance = (float)g_Tolerance;
    float softness = 20.0f;
    float tolPlusSoft = tolerance + softness;

    for (UINT y = 0; y < height; y++) {
        UINT* srcRow = (UINT*)(srcPtr + y * srcData.Stride);
        UINT* dstRow = (UINT*)(dstPtr + y * dstData.Stride);

        for (UINT x = 0; x < width; x++) {
            UINT pixel = srcRow[x];
            BYTE b = pixel & 0xFF;
            BYTE g = (pixel >> 8) & 0xFF;
            BYTE r = (pixel >> 16) & 0xFF;
            BYTE a = (pixel >> 24) & 0xFF;

            float dr = (float)r - (float)g_TargetR;
            float dg = (float)g - (float)g_TargetG;
            float db = (float)b - (float)g_TargetB;
            float distance = sqrtf(dr*dr + dg*dg + db*db);

            BYTE newAlpha = a;
            if (distance < tolerance) {
                newAlpha = 0;
            } else if (distance < tolPlusSoft) {
                float factor = (distance - tolerance) / softness;
                newAlpha = (BYTE)(factor * 255.0f);
            }

            dstRow[x] = (pixel & 0x00FFFFFF) | ((UINT)newAlpha << 24);
        }
    }

    g_SourceBitmap->UnlockBits(&srcData);
    g_PreviewBitmap->UnlockBits(&dstData);

    InvalidateRect(hwnd, NULL, FALSE);
}

// تصدير الصورة المفرغة كملف RAW (مصفوفة RGBA خام 32-bit)
bool ExportToRAW(const WCHAR* filePath, Bitmap* bmp) {
    UINT w = bmp->GetWidth();
    UINT h = bmp->GetHeight();
    Rect rect(0, 0, w, h);
    BitmapData data;

    if (bmp->LockBits(&rect, ImageLockModeRead, PixelFormat32bppARGB, &data) != Ok) return false;

    FILE* f = _wfopen(filePath, L"wb");
    if (!f) {
        bmp->UnlockBits(&data);
        return false;
    }

    BYTE* ptr = (BYTE*)data.Scan0;
    std::vector<BYTE> rowBuf(w * 4);

    for (UINT y = 0; y < h; y++) {
        UINT* row = (UINT*)(ptr + y * data.Stride);
        for (UINT x = 0; x < w; x++) {
            UINT px = row[x];
            rowBuf[x * 4 + 0] = (px >> 16) & 0xFF; // R
            rowBuf[x * 4 + 1] = (px >> 8) & 0xFF;  // G
            rowBuf[x * 4 + 2] = px & 0xFF;         // B
            rowBuf[x * 4 + 3] = (px >> 24) & 0xFF; // A
        }
        fwrite(rowBuf.data(), 1, w * 4, f);
    }

    fclose(f);
    bmp->UnlockBits(&data);
    return true;
}

// تصدير الصورة المفرغة كملف SVG متجه نظيف (دمج البكسلات المتجاورة أفقياً)
bool ExportToSVG(const WCHAR* filePath, Bitmap* bmp) {
    UINT w = bmp->GetWidth();
    UINT h = bmp->GetHeight();
    Rect rect(0, 0, w, h);
    BitmapData data;

    if (bmp->LockBits(&rect, ImageLockModeRead, PixelFormat32bppARGB, &data) != Ok) return false;

    FILE* f = _wfopen(filePath, L"w");
    if (!f) {
        bmp->UnlockBits(&data);
        return false;
    }

    fprintf(f, "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n");
    fprintf(f, "<svg xmlns=\"http://w3.org\" viewBox=\"0 0 %u %u\" width=\"%u\" height=\"%u\" shape-rendering=\"crispEdges\">\n", w, h, w, h);

    BYTE* ptr = (BYTE*)data.Scan0;
    for (UINT y = 0; y < h; y++) {
        UINT* row = (UINT*)(ptr + y * data.Stride);
        UINT x = 0;
        while (x < w) {
            UINT px = row[x];
            BYTE a = (px >> 24) & 0xFF;
            if (a < 10) {
                x++;
                continue;
            }
            BYTE r = (px >> 16) & 0xFF;
            BYTE g = (px >> 8) & 0xFF;
            BYTE b = px & 0xFF;

            // دمج البكسلات المتطابقة المتجاورة في مستطيل واحد لتقليل حجم ملف SVG
            UINT runLen = 1;
            while (x + runLen < w && row[x + runLen] == px) {
                runLen++;
            }

            if (a == 255) {
                fprintf(f, "  <rect x=\"%u\" y=\"%u\" width=\"%u\" height=\"1\" fill=\"#%02X%02X%02X\"/>\n", x, y, runLen, r, g, b);
            } else {
                fprintf(f, "  <rect x=\"%u\" y=\"%u\" width=\"%u\" height=\"1\" fill=\"#%02X%02X%02X\" fill-opacity=\"%.2f\"/>\n", x, y, runLen, r, g, b, a / 255.0f);
            }
            x += runLen;
        }
    }

    fprintf(f, "</svg>\n");
    fclose(f);
    bmp->UnlockBits(&data);
    return true;
}

// استيراد ملف RAW تلقائياً عبر حساب الأبعاد من حجم البايتات
Bitmap* LoadRAWBitmap(const WCHAR* filePath) {
    FILE* f = _wfopen(filePath, L"rb");
    if (!f) return NULL;

    fseek(f, 0, SEEK_END);
    long fileSize = ftell(f);
    fseek(f, 0, SEEK_SET);

    if (fileSize <= 0) {
        fclose(f);
        return NULL;
    }

    std::vector<BYTE> buffer(fileSize);
    fread(buffer.data(), 1, fileSize, f);
    fclose(f);

    // تحديد الأبعاد والنوع بناءً على حجم الملف (دعم المقاسات الشائعة والمربعة)
    UINT w = 0, h = 0;
    int channels = 4; // افتراضي RGBA

    // مقاس شعارك الشهير 248x182 (Grayscale 8-bit = 45136 bytes)
    if (fileSize == 248 * 182) {
        w = 248; h = 182; channels = 1;
    } else if (fileSize == 320 * 180) {
        w = 320; h = 180; channels = 1;
    } else if (fileSize == 320 * 180 * 4) {
        w = 320; h = 180; channels = 4;
    } else if (fileSize % 4 == 0) {
        UINT pixels = (UINT)(fileSize / 4);
        UINT side = (UINT)sqrt((double)pixels);
        if (side * side == pixels) {
            w = side; h = side; channels = 4;
        } else {
            // افتراض نسبة 16:9 أو عرض تلقائي
            w = side; h = pixels / side; channels = 4;
        }
    } else {
        UINT side = (UINT)sqrt((double)fileSize);
        w = side; h = (UINT)(fileSize / side); channels = 1;
    }

    if (w == 0 || h == 0) return NULL;

    Bitmap* bmp = new Bitmap(w, h, PixelFormat32bppARGB);
    Rect rect(0, 0, w, h);
    BitmapData data;
    bmp->LockBits(&rect, ImageLockModeWrite, PixelFormat32bppARGB, &data);

    BYTE* dstPtr = (BYTE*)data.Scan0;
    for (UINT y = 0; y < h; y++) {
        UINT* row = (UINT*)(dstPtr + y * data.Stride);
        for (UINT x = 0; x < w; x++) {
            size_t idx = (y * w + x) * channels;
            if (channels == 4 && idx + 3 < buffer.size()) {
                BYTE r = buffer[idx], g = buffer[idx + 1], b = buffer[idx + 2], a = buffer[idx + 3];
                row[x] = ((UINT)a << 24) | ((UINT)r << 16) | ((UINT)g << 8) | (UINT)b;
            } else if (channels == 1 && idx < buffer.size()) {
                BYTE v = buffer[idx];
                row[x] = (0xFF000000) | ((UINT)v << 16) | ((UINT)v << 8) | (UINT)v;
            }
        }
    }

    bmp->UnlockBits(&data);
    return bmp;
}

bool LoadAndProcessImage(HWND hwnd, const WCHAR* inputPath) {
    Bitmap* src = NULL;
    const WCHAR* ext = wcsrchr(inputPath, L'.');

    if (ext && (_wcsicmp(ext, L".raw") == 0)) {
        src = LoadRAWBitmap(inputPath);
    } else {
        src = new Bitmap(inputPath);
        if (src->GetLastStatus() != Ok) {
            delete src;
            src = NULL;
        }
    }

    if (!src) return false;

    if (g_SourceBitmap) delete g_SourceBitmap;
    g_SourceBitmap = src;
    g_HasPickedColor = false;

    ReprocessFromMemory(hwnd);
    return true;
}

void SavePreviewAs(HWND hwnd) {
    if (!g_PreviewBitmap) return;

    OPENFILENAMEW ofn;
    WCHAR szSaveFile[MAX_PATH] = L"output";

    ZeroMemory(&ofn, sizeof(ofn));
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd;
    ofn.lpstrFilter =
        L"PNG Transparent Image (*.png)\0*.png\0"
        L"Vector SVG Graphic (*.svg)\0*.svg\0"
        L"RAW Pixel Data 32-bit RGBA (*.raw)\0*.raw\0";
    ofn.nFilterIndex = 1;
    ofn.lpstrFile = szSaveFile;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;

    if (GetSaveFileNameW(&ofn)) {
// إضافة الامتداد تلقائياً حسب اختيار المستخدم من القائمة
WCHAR* ext = wcsrchr(szSaveFile, L'.');
if (!ext) {
if (ofn.nFilterIndex == 1) wcscat_s(szSaveFile, MAX_PATH, L".png");
else if (ofn.nFilterIndex == 2) wcscat_s(szSaveFile, MAX_PATH, L".svg");
else if (ofn.nFilterIndex == 3) wcscat_s(szSaveFile, MAX_PATH, L".raw");
}
bool saved = false;
if (ofn.nFilterIndex == 2 || (ext && _wcsicmp(ext, L".svg") == 0)) {
saved = ExportToSVG(szSaveFile, g_PreviewBitmap);
} else if (ofn.nFilterIndex == 3 || (ext && _wcsicmp(ext, L".raw") == 0)) {
saved = ExportToRAW(szSaveFile, g_PreviewBitmap);
} else {
CLSID pngClsid;
GetEncoderClsid(L"image/png", &pngClsid);
saved = (g_PreviewBitmap->Save(szSaveFile, &pngClsid, NULL) == Ok);
}
if (saved) {
SetWindowTextW(hStatusLabel, L"Exported successfully (PNG / SVG / RAW)!");
} else {
SetWindowTextW(hStatusLabel, L"Error saving file.");
}
}
}
void SelectAndProcessFile(HWND hwnd) {
OPENFILENAMEW ofn;
WCHAR szFile[MAX_PATH] = { 0 };
ZeroMemory(&ofn, sizeof(ofn));
ofn.lStructSize = sizeof(ofn);
ofn.hwndOwner = hwnd;
ofn.lpstrFile = szFile;
ofn.nMaxFile = MAX_PATH;
ofn.lpstrFilter = L"Supported Images (*.png;*.jpg;*.jpeg;*.bmp;*.raw)\0*.png;*.jpg;*.jpeg;*.bmp;*.raw\0All Files\0*.*\0";
ofn.nFilterIndex = 1;
ofn.Flags = OFN_PATHMUSTEXIST | OFN_FILEMUSTEXIST;
if (GetOpenFileNameW(&ofn)) {
if (LoadAndProcessImage(hwnd, szFile)) {
SetWindowTextW(hStatusLabel, L"Loaded! Click any color to erase, or export as PNG/SVG/RAW");
} else {
SetWindowTextW(hStatusLabel, L"Error: Could not load file.");
}
}
}
void AddRoundedRect(GraphicsPath& path, Rect r, int radius) {
int d = radius * 2;
path.AddArc(r.X, r.Y, d, d, 180, 90);
path.AddArc(r.X + r.Width - d, r.Y, d, d, 270, 90);
path.AddArc(r.X + r.Width - d, r.Y + r.Height - d, d, d, 0, 90);
path.AddArc(r.X, r.Y + r.Height - d, d, d, 90, 90);
path.CloseFigure();
}
void DrawCheckerboard(Graphics& g, Rect area) {
int tileSize = 12;
SolidBrush lightTile(Color(255, 52, 57, 68));
SolidBrush darkTile(Color(255, 36, 40, 48));
g.SetClip(area);
for (int y = area.Y; y < area.Y + area.Height; y += tileSize) {
for (int x = area.X; x < area.X + area.Width; x += tileSize) {
bool isEven = (((x - area.X) / tileSize) + ((y - area.Y) / tileSize)) % 2 == 0;
g.FillRectangle(isEven ? &lightTile : &darkTile, x, y, tileSize, tileSize);
}
}
g.ResetClip();
}
void DrawCustomSliderAndColor(Graphics& g) {
FontFamily fontFamily(L"Segoe UI");
Font font(&fontFamily, 13, FontStyleRegular, UnitPixel);
SolidBrush textBrush(Color(255, 210, 215, 225));
WCHAR tolText[32];
swprintf(tolText, 32, L"Tolerance: %d", g_Tolerance);
g.DrawString(tolText, -1, &font, PointF(28.0f, 308.0f), &textBrush);
int trackY = g_SliderRect.Y + g_SliderRect.Height / 2 - 3;
Rect trackBg(g_SliderRect.X, trackY, g_SliderRect.Width, 6);
GraphicsPath pathBg;
AddRoundedRect(pathBg, trackBg, 3);
SolidBrush brushTrackBg(Color(255, 42, 46, 56));
g.FillPath(&brushTrackBg, &pathBg);
float ratio = (float)(g_Tolerance - 1) / (float)(g_MaxTolerance - 1);
int fillW = (int)(g_SliderRect.Width * ratio);
if (fillW > 4) {
Rect trackFill(g_SliderRect.X, trackY, fillW, 6);
GraphicsPath pathFill;
AddRoundedRect(pathFill, trackFill, 3);
SolidBrush brushTrackFill(Color(255, 46, 175, 115));
g.FillPath(&brushTrackFill, &pathFill);
}
int thumbX = g_SliderRect.X + fillW - 8;
int thumbY = g_SliderRect.Y + g_SliderRect.Height / 2 - 8;
SolidBrush thumbShadow(Color(80, 0, 0, 0));
SolidBrush thumbBrush(Color(255, 245, 248, 252));
Pen thumbBorder(Color(255, 46, 175, 115), 2.0f);
g.FillEllipse(&thumbShadow, thumbX, thumbY + 2, 16, 16);
g.FillEllipse(&thumbBrush, thumbX, thumbY, 16, 16);
g.DrawEllipse(&thumbBorder, thumbX, thumbY, 16, 16);
Rect colorSwatch(430, 305, 24, 24);
SolidBrush swatchBrush(Color(255, g_TargetR, g_TargetG, g_TargetB));
Pen swatchPen(Color(255, 120, 128, 145), 1.5f);
g.FillEllipse(&swatchBrush, colorSwatch);
g.DrawEllipse(&swatchPen, colorSwatch);
}
void DrawModernButton(Graphics& g, Rect r, const WCHAR* text, bool isPrimary, bool isEnabled, bool isHovered) {
GraphicsPath path;
AddRoundedRect(path, r, 8);
Color fillColor;
if (!isEnabled) {
fillColor = Color(255, 30, 33, 40);
} else if (isPrimary) {
fillColor = isHovered ? Color(255, 46, 155, 108) : Color(255, 38, 130, 90);
} else {
fillColor = isHovered ? Color(255, 58, 64, 78) : Color(255, 44, 49, 60);
}
SolidBrush brush(fillColor);
g.FillPath(&brush, &path);
Pen borderPen(isEnabled ? Color(255, 85, 92, 108) : Color(255, 45, 49, 58), 1.0f);
g.DrawPath(&borderPen, &path);
FontFamily fontFamily(L"Segoe UI");
Font font(&fontFamily, 14, FontStyleBold, UnitPixel);
SolidBrush textBrush(isEnabled ? Color(255, 255, 255, 255) : Color(255, 100, 106, 118));
StringFormat fmt;
fmt.SetAlignment(StringAlignmentCenter);
fmt.SetLineAlignment(StringAlignmentCenter);
RectF rf((REAL)r.X, (REAL)r.Y, (REAL)r.Width, (REAL)r.Height);
g.DrawString(text, -1, &font, rf, &fmt, &textBrush);
}
void UpdateSliderFromMouseX(HWND hwnd, int mouseX) {
int relX = mouseX - g_SliderRect.X;
if (relX < 0) relX = 0;
if (relX > g_SliderRect.Width) relX = g_SliderRect.Width;
int newTol = 1 + (int)(((float)relX / (float)g_SliderRect.Width) * (g_MaxTolerance - 1));
if (newTol != g_Tolerance) {
g_Tolerance = newTol;
if (g_SourceBitmap) {
ReprocessFromMemory(hwnd);
} else {
InvalidateRect(hwnd, NULL, FALSE);
}
}
}
LRESULT CALLBACK WindowProc(HWND hwnd, UINT uMsg, WPARAM wParam, LPARAM lParam) {
Rect btnSelectRect(28, 348, 140, 40);
Rect btnCompareRect(180, 348, 132, 40);
Rect btnSaveRect(324, 348, 148, 40);
switch (uMsg) {
case WM_CREATE: {
DragAcceptFiles(hwnd, TRUE);
BOOL useDarkMode = TRUE;
DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &useDarkMode, sizeof(useDarkMode));
hFontTitle = CreateFontW(20, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
hFontSub = CreateFontW(13, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
hStatusLabel = CreateWindowW(L"STATIC", L"Drop PNG, JPG, BMP, or RAW • Export as PNG, SVG, or RAW",
WS_VISIBLE | WS_CHILD | SS_CENTER,
20, 402, 460, 22, hwnd, NULL, NULL, NULL);
SendMessageW(hStatusLabel, WM_SETFONT, (WPARAM)hFontSub, TRUE);
break;
}
case WM_LBUTTONDOWN: {
int mx = LOWORD(lParam);
int my = HIWORD(lParam);
Point pt(mx, my);
Rect hitSlider(g_SliderRect.X - 10, g_SliderRect.Y - 6, g_SliderRect.Width + 20, g_SliderRect.Height + 12);
if (hitSlider.Contains(pt)) {
g_IsDraggingSlider = true;
SetCapture(hwnd);
UpdateSliderFromMouseX(hwnd, mx);
return 0;
}
if (g_SourceBitmap && g_ImageDrawRect.Contains(pt)) {
float normX = (float)(mx - g_ImageDrawRect.X) / (float)g_ImageDrawRect.Width;
float normY = (float)(my - g_ImageDrawRect.Y) / (float)g_ImageDrawRect.Height;
UINT imgX = (UINT)(normX * g_SourceBitmap->GetWidth());
UINT imgY = (UINT)(normY * g_SourceBitmap->GetHeight());
if (imgX < g_SourceBitmap->GetWidth() && imgY < g_SourceBitmap->GetHeight()) {
Color picked;
g_SourceBitmap->GetPixel(imgX, imgY, &picked);
g_TargetR = picked.GetR();
g_TargetG = picked.GetG();
g_TargetB = picked.GetB();
g_HasPickedColor = true;
ReprocessFromMemory(hwnd);
WCHAR msg[100];
swprintf(msg, 100, L"Picked color RGB(%d, %d, %d) • Adjust slider or Save", g_TargetR, g_TargetG, g_TargetB);
SetWindowTextW(hStatusLabel, msg);
}
return 0;
}
if (btnSelectRect.Contains(pt)) {
SelectAndProcessFile(hwnd);
} else if (g_PreviewBitmap && btnSaveRect.Contains(pt)) {
SavePreviewAs(hwnd);
} else if (g_SourceBitmap && btnCompareRect.Contains(pt)) {
g_IsComparing = true;
SetCapture(hwnd);
InvalidateRect(hwnd, NULL, FALSE);
}
break;
}
case WM_MOUSEMOVE: {
int mx = (short)LOWORD(lParam);
int my = (short)HIWORD(lParam);
Point pt(mx, my);
if (g_IsDraggingSlider) {
UpdateSliderFromMouseX(hwnd, mx);
return 0;
}
int newHover = 0;
if (btnSelectRect.Contains(pt)) newHover = 1;
else if (btnCompareRect.Contains(pt)) newHover = 2;
else if (btnSaveRect.Contains(pt)) newHover = 3;
if (newHover != g_HoverBtn) {
g_HoverBtn = newHover;
InvalidateRect(hwnd, NULL, FALSE);
}
break;
}
case WM_LBUTTONUP: {
if (g_IsDraggingSlider) {
g_IsDraggingSlider = false;
ReleaseCapture();
}
if (g_IsComparing) {
g_IsComparing = false;
ReleaseCapture();
InvalidateRect(hwnd, NULL, FALSE);
}
break;
}
case WM_DROPFILES: {
HDROP hDrop = (HDROP)wParam;
WCHAR filePath[MAX_PATH];
if (DragQueryFileW(hDrop, 0, filePath, MAX_PATH)) {
if (LoadAndProcessImage(hwnd, filePath)) {
SetWindowTextW(hStatusLabel, L"Loaded! Click any color to erase, or export as PNG/SVG/RAW");
} else {
SetWindowTextW(hStatusLabel, L"Failed to process dropped file.");
}
}
DragFinish(hDrop);
break;
}
case WM_ERASEBKGND:
return 1;
case WM_PAINT: {
PAINTSTRUCT ps;
HDC hdc = BeginPaint(hwnd, &ps);
RECT clientRect;
GetClientRect(hwnd, &clientRect);
HDC memDC = CreateCompatibleDC(hdc);
HBITMAP memBmp = CreateCompatibleBitmap(hdc, clientRect.right, clientRect.bottom);
HBITMAP oldBmp = (HBITMAP)SelectObject(memDC, memBmp);
FillRect(memDC, &clientRect, hBrushBg);
Graphics graphics(memDC);
graphics.SetSmoothingMode(SmoothingModeAntiAlias);
graphics.SetInterpolationMode(InterpolationModeHighQualityBicubic); // الحفاظ على حدة البكسلات
Bitmap* activeBmp = g_IsComparing ? g_SourceBitmap : g_PreviewBitmap;
if (activeBmp != NULL) {
DrawCheckerboard(graphics, g_PreviewBox);
float imgW = (float)activeBmp->GetWidth();
float imgH = (float)activeBmp->GetHeight();
float scale = fminf((float)(g_PreviewBox.Width - 20) / imgW, (float)(g_PreviewBox.Height - 20) / imgH);
int drawW = (int)(imgW * scale);
int drawH = (int)(imgH * scale);
int drawX = g_PreviewBox.X + (g_PreviewBox.Width - drawW) / 2;
int drawY = g_PreviewBox.Y + (g_PreviewBox.Height - drawH) / 2;
g_ImageDrawRect = Rect(drawX, drawY, drawW, drawH);
graphics.DrawImage(activeBmp, drawX, drawY, drawW, drawH);
Pen borderPen(g_IsComparing ? Color(255, 220, 165, 50) : Color(255, 46, 175, 115), 2.0f);
graphics.DrawRectangle(&borderPen, g_PreviewBox);
} else {
GraphicsPath dropPath;
AddRoundedRect(dropPath, g_PreviewBox, 12);
SolidBrush panelBrush(Color(255, 28, 31, 38));
graphics.FillPath(&panelBrush, &dropPath);
Pen dashPen(Color(255, 80, 88, 105), 1.5f);
dashPen.SetDashStyle(DashStyleDash);
graphics.DrawPath(&dashPen, &dropPath);
SetBkMode(memDC, TRANSPARENT);
SetTextColor(memDC, RGB(240, 242, 245));
SelectObject(memDC, hFontTitle);
RECT titleRect = { 28, 125, 472, 160 };
DrawTextW(memDC, L"Drop Image Here", -1, &titleRect, DT_CENTER | DT_SINGLELINE);
SetTextColor(memDC, RGB(145, 153, 170));
SelectObject(memDC, hFontSub);
RECT subRect = { 28, 162, 472, 192 };
DrawTextW(memDC, L"Supports PNG, JPG, BMP, RAW • Export PNG / SVG / RAW", -1, &subRect, DT_CENTER | DT_SINGLELINE);
}
DrawCustomSliderAndColor(graphics);
bool hasImg = (g_PreviewBitmap != NULL);
DrawModernButton(graphics, btnSelectRect, L"Select Image", false, true, g_HoverBtn == 1);
DrawModernButton(graphics, btnCompareRect, g_IsComparing ? L"Original" : L"Hold Compare", false, hasImg, g_HoverBtn == 2);
DrawModernButton(graphics, btnSaveRect, L"Save As...", true, hasImg, g_HoverBtn == 3);
BitBlt(hdc, 0, 0, clientRect.right, clientRect.bottom, memDC, 0, 0, SRCCOPY);
SelectObject(memDC, oldBmp);
DeleteObject(memBmp);
DeleteDC(memDC);
EndPaint(hwnd, &ps);
return 0;
}
case WM_CTLCOLORSTATIC: {
HDC hdcStatic = (HDC)wParam;
SetTextColor(hdcStatic, RGB(135, 205, 155));
SetBkColor(hdcStatic, RGB(18, 20, 25));
return (INT_PTR)hBrushBg;
}
case WM_DESTROY: {
if (g_SourceBitmap) delete g_SourceBitmap;
if (g_PreviewBitmap) delete g_PreviewBitmap;
DeleteObject(hBrushBg);
DeleteObject(hFontTitle);
DeleteObject(hFontSub);
PostQuitMessage(0);
return 0;
}
}
return DefWindowProcW(hwnd, uMsg, wParam, lParam);
}
int WINAPI WinMain(HINSTANCE hInstance, HINSTANCE hPrevInstance, LPSTR lpCmdLine, int nCmdShow) {
GdiplusStartupInput gdiplusStartupInput;
ULONG_PTR gdiplusToken;
GdiplusStartup(&gdiplusToken, &gdiplusStartupInput, NULL);
const WCHAR CLASS_NAME[] = L"MDProStudioProWindow";
WNDCLASSW wc = { 0 };
wc.lpfnWndProc = WindowProc;
wc.hInstance = hInstance;
wc.lpszClassName = CLASS_NAME;
wc.hbrBackground = hBrushBg;
wc.hCursor = LoadCursor(NULL, IDC_ARROW);
wc.hIcon = LoadIcon(hInstance, MAKEINTRESOURCE(1));
RegisterClassW(&wc);
int winW = 516, winH = 472;
int posX = (GetSystemMetrics(SM_CXSCREEN) - winW) / 2;
int posY = (GetSystemMetrics(SM_CYSCREEN) - winH) / 2;
HWND hwnd = CreateWindowExW(
0, CLASS_NAME, L"MDPro • Background Remover Studio",
WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
posX, posY, winW, winH,
NULL, NULL, hInstance, NULL
);
if (!hwnd) return 0;
ShowWindow(hwnd, nCmdShow);
MSG msg = { 0 };
while (GetMessage(&msg, NULL, 0, 0)) {
TranslateMessage(&msg);
DispatchMessage(&msg);
}
GdiplusShutdown(gdiplusToken);
return 0;
}
