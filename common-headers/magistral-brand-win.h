//------------------------------------------------------------------------------
//
//      MAGISTRAL branding: Windows integration helpers
//
//------------------------------------------------------------------------------
/*!
 * \file
 * \brief Служебная функция для Windows: установка AppUserModelID процесса,
 *        чтобы все окна комплекса MAGISTRAL группировались в одну иконку
 *        на панели задач Windows.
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

#    include "magistral-brand.h"

// SetCurrentProcessExplicitAppUserModelID объявлена в shobjidl_core.h.
// Заголовок <shobjidl.h> тянет COM-типы, конфликтующие с std::byte в С++17,
// поэтому объявляем только нужную функцию (реализация — shell32.dll).
extern "C" HRESULT WINAPI SetCurrentProcessExplicitAppUserModelID(PCWSTR AppID);

/// Установить AppUserModelID текущего процесса (вызывать до создания окон)
inline void setMagistralAppUserModelId()
{
    SetCurrentProcessExplicitAppUserModelID(MAGISTRAL_APP_ID);
}
#else
/// На других платформах группировка окон не требуется
inline void setMagistralAppUserModelId() {}
#endif
