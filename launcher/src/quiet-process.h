#pragma once

#include <QProcess>

#ifdef Q_OS_WIN
#include <windows.h>

// Для графических программ убираем только консоль, сохраняя видимость окна.
inline void configureGuiProcess(QProcess &process)
{
    process.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments *args) {
        args->flags &= ~CREATE_NEW_CONSOLE;
        args->flags |= CREATE_NO_WINDOW;
    });
}

inline void configureQuietProcess(QProcess &process)
{
    process.setCreateProcessArgumentsModifier(
        [](QProcess::CreateProcessArguments *arguments)
        {
            arguments->flags &= ~CREATE_NEW_CONSOLE;
            arguments->flags |= CREATE_NO_WINDOW;
            arguments->startupInfo->dwFlags |= STARTF_USESHOWWINDOW;
            arguments->startupInfo->wShowWindow = SW_HIDE;
        });
}
#else
inline void configureGuiProcess(QProcess &) {}
inline void configureQuietProcess(QProcess &)
{
}
#endif
