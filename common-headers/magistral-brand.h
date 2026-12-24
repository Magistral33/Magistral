//------------------------------------------------------------------------------
//
//      MAGISTRAL branding constants
//
//------------------------------------------------------------------------------
/*!
 * \file
 * \brief Общие идентификаторы брендинга комплекса MAGISTRAL:
 *        заголовок окон, AppUserModelID (группировка на панели задач Windows)
 *        и номер иконки в ресурсах исполняемых файлов (IDI_ICON1).
 */

#pragma once

#ifndef MAGISTRAL_APP_ID
/// AppUserModelID: все окна комплекса (лаунчер, viewer, route-map, симулятор)
/// группируются в одну иконку на панели задач Windows.
#define MAGISTRAL_APP_ID L"Magistral.RRS.Simulator"
#endif

/// Номер ресурса главной иконки приложения (см. resource.h, IDI_ICON1)
#define MAGISTRAL_ICON_ID 101

/// Заголовок окна лаунчера (задаётся в launcher/forms/mainwindow.ui)
#define MAGISTRAL_LAUNCHER_TITLE L"MAGISTRAL"

/// Заголовок окна viewer: только латиница (см. magistral-window-style.h)
#define MAGISTRAL_VIEWER_TITLE_W L"MAGISTRAL"

/// Префикс заголовка окна (UTF-8): маршрут в route-map дописывается справа
#define MAGISTRAL_WINDOW_PREFIX_UTF8 "MAGISTRAL \u2014 "

/// Заголовок окна route-map
#define MAGISTRAL_ROUTE_MAP_TITLE L"MAGISTRAL \u2014 \u041a\u0430\u0440\u0442\u0430 \u043c\u0430\u0440\u0448\u0440\u0443\u0442\u0430"
