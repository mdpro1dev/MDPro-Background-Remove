#include <windows.h>
#include <commdlg.h>
#include <stdio.h>
#include <math.h>

#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"

#define ID_BTN_SELECT 101

// دالة معالجة الصورة وتفريغ الخلفية تلقائياً
int ProcessImage(const char* inputPath, char* outputPath) {
    int width, height, channels;
    unsigned char *img = stbi_load(inputPath, &width, &height, &channels, 4);
    if (!img) return 0;

    // التقاط لون الخلفية من الزاوية العلوية اليسرى (0,0)
    unsigned char bg_r = img;
    unsigned char bg_g = img;
    unsigned char bg_b = img;

    float tolerance = 45.0f;
    float softness = 20.0f;

    int total_pixels = width * height;
    for (int i = 0; i < total_pixels; i++) {
        int idx = i * 4;
        float dr = (float)img[idx]     - (float)bg_r;
        float dg = (float)img[idx + 1] - (float)bg_g;
        float db = (float)img[idx + 2] - (float)bg_b;
        float distance = sqrtf(dr*dr + dg*dg + db*db);

        if (distance < tolerance) {
            img[idx + 3] = 0;
        } else if (distance < (tolerance + softness)) {
            float alpha_factor = (distance - tolerance) / softness;
            img[idx + 3] = (unsigned char)(alpha_factor * 255.0f);
        }
    }

    // إنشاء اسم الملف الناتج بجانب الصورة الأصلية
    snprintf(outputPath, MAX_PATH, "%s_transparent.png", inputPath);
    int success = stbi_write_png(outputPath, width, height, 4, img, width * 4);
    stbi_image_free(img);
    return success;
}

// دالة فتح نافذة اختيار الصورة من الجهاز
void SelectAndProcessFile(HWND hwnd) {
    OPENFILENAMEA ofn;
    char szFile[MAX_PATH] = { 0 };
    char outFile[MAX_PATH] = { 0 };

    ZeroMemory(&ofn, sizeof(ofn));
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd;
    ofn.lpstrFile = szFile;
    ofn.nMaxFile = sizeof(szFile);
    ofn.lpstrFilter = "Images (*.png;*.jpg;*.jpeg;*.bmp)\0*.png;*.jpg;*.jpeg;*.bmp\0All Files\0*.*\0";
    ofn.nFilterIndex = 1;
    ofn.Flags = OFN_PATHMUSTEXIST | OFN_FILEMUSTEXIST;

    if (GetOpenFileNameA(&ofn)) {
        if (ProcessImage(szFile, outFile)) {
            char msg[MAX_PATH + 100];
            snprintf(msg, sizeof(msg), "تم تفريغ الخلفية بنجاح!\nتم حفظ الصورة في:\n%s", outFile);
            MessageBoxA(hwnd, msg, "نجاح العملية - MDPro Tool", MB_OK | MB_ICONINFORMATION);
        } else {
            MessageBoxA(hwnd, "فشل في قراءة أو حفظ الصورة.", "خطأ", MB_OK | MB_ICONERROR);
        }
    }
}

// معالج أحداث النافذة (الأزرار والإغلاق)
LRESULT CALLBACK WindowProc(HWND hwnd, UINT uMsg, WPARAM wParam, LPARAM lParam) {
    switch (uMsg) {
        case WM_CREATE: {
            // إضافة نص توضيحي داخل النافذة
            CreateWindowA("STATIC", "أداة تفريغ الخلفية التلقائية (Color to Alpha)",
                WS_VISIBLE | WS_CHILD | SS_CENTER,
                20, 25, 340, 25, hwnd, NULL, NULL, NULL);

            // إنشاء زر اختيار الصورة
            CreateWindowA("BUTTON", "اختيار صورة وتفريغ الخلفية",
                WS_VISIBLE | WS_CHILD | BS_DEFPUSHBUTTON,
                80, 70, 220, 45, hwnd, (HMENU)ID_BTN_SELECT, NULL, NULL);
            break;
        }
        case WM_COMMAND: {
            if (LOWORD(wParam) == ID_BTN_SELECT) {
                SelectAndProcessFile(hwnd);
            }
            break;
        }
        case WM_DESTROY: {
            PostQuitMessage(0);
            return 0;
        }
    }
    return DefWindowProcA(hwnd, uMsg, wParam, lParam);
}

// نقطة انطلاق البرنامج الرسومي (بدون نافذة CMD)
int WINAPI WinMain(HINSTANCE hInstance, HINSTANCE hPrevInstance, LPSTR lpCmdLine, int nCmdShow) {
    const char CLASS_NAME[] = "MDProBGWindow";

    WNDCLASSA wc = { 0 };
    wc.lpfnWndProc = WindowProc;
    wc.hInstance = hInstance;
    wc.lpszClassName = CLASS_NAME;
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);

    RegisterClassA(&wc);

    // إنشاء نافذة البرنامج الرئيسية في منتصف الشاشة
    HWND hwnd = CreateWindowExA(
        0, CLASS_NAME, "MDPro Background Remover",
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
        CW_USEDEFAULT, CW_USEDEFAULT, 400, 180,
        NULL, NULL, hInstance, NULL
    );

    if (hwnd == NULL) return 0;

    ShowWindow(hwnd, nCmdShow);

    MSG msg = { 0 };
    while (GetMessage(&msg, NULL, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }

    return 0;
}
