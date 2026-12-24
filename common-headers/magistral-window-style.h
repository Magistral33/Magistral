//------------------------------------------------------------------------------
//
//      MAGISTRAL: оформление окна на уровне WinAPI
//
//------------------------------------------------------------------------------
/*!
 * \file
 * \brief Принудительно задаёт заголовок и иконку нативного окна Windows (HWND).
 *
 *        Нужно для окна viewer, создаваемого VSG: заголовок окна и иконка
 *        выставляются напрямую через WinAPI, независимо от того, как VSG
 *        обработал WindowTraits (кодировка заголовка, иконка класса окна).
 */

#pragma once

#ifdef _WIN32
#    ifndef WIN32_LEAN_AND_MEAN
#        define WIN32_LEAN_AND_MEAN
#    endif
#    ifndef NOMINMAX
#        define NOMINMAX
#    endif
#    include <windows.h>
#    include <shellapi.h>
#    include <dwmapi.h>

#    include "magistral-resource.h"

/// Заголовок окна viewer. Только латиница — не зависит от кодовой страницы
/// системы и не превращается в "кракозябры" при CreateWindowExA.
#define MAGISTRAL_VIEWER_WINDOW_TITLE L"MAGISTRAL"

/// Установить заголовок и иконку окна (большую и малую) из ресурса exe
inline void applyMagistralWindowStyle(HWND hwnd, LPCWSTR title, int iconResourceId)
{
    if (hwnd == nullptr)
    {
        return;
    }

    if (title != nullptr)
    {
        SetWindowTextW(hwnd, title);
    }

    // Стандартная системная тёмная шапка заголовка — такая же, как у лаунчера
    BOOL useDarkMode = TRUE;
    DwmSetWindowAttribute(hwnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */,
                          &useDarkMode, sizeof(useDarkMode));

    HINSTANCE instance = GetModuleHandleW(nullptr);

    // Большая иконка — размер системной иконки (панель задач, Alt+Tab)
    HICON largeIcon = static_cast<HICON>(LoadImageW(instance,
                                                   MAKEINTRESOURCEW(iconResourceId),
                                                   IMAGE_ICON,
                                                   GetSystemMetrics(SM_CXICON),
                                                   GetSystemMetrics(SM_CYICON),
                                                   LR_DEFAULTCOLOR));

    // Малая иконка — заголовок окна (кнопка в заголовке)
    HICON smallIcon = static_cast<HICON>(LoadImageW(instance,
                                                   MAKEINTRESOURCEW(iconResourceId),
                                                   IMAGE_ICON,
                                                   GetSystemMetrics(SM_CXSMICON),
                                                   GetSystemMetrics(SM_CYSMICON),
                                                   LR_DEFAULTCOLOR));

    SendMessageW(hwnd, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(largeIcon));
    SendMessageW(hwnd, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(smallIcon));

    // Explorer кэширует иконку окна — просим перечитать её
    RedrawWindow(hwnd, nullptr, nullptr, RDW_FRAME | RDW_INVALIDATE);
}
#endif
