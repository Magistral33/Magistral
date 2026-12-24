#pragma once

#include <QProcess>

#ifdef Q_OS_WIN
#include <windows.h>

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
inline void configureQuietProcess(QProcess &)
{
}
#endif
