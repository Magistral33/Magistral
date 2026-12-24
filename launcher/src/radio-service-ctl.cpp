//------------------------------------------------------------------------------
// Надзиратель локального голосового сервиса ДСП.
//
// Лаунчер запускает себя с флагом --radio-service (без окна). Этот процесс
// остаётся на всю сессию рейса: находит deploy\ai\radio_dsp.py и Python,
// запускает сервис без окна консоли, следит за ним и перезапускает при
// падении. По файлу deploy\ai\radio_service_kill (лаунчер создаёт его при
// закрытии и при новом запуске рейса) сервис и надзиратель завершаются
// корректно, удаляя pid-файлы.
//
// Сам сервис не требует Qt: обмен с кабиной идёт через JSON-файлы
// deploy\ai\radio_state.json и deploy\ai\radio_cmd.json.
//------------------------------------------------------------------------------

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include "quiet-process.h"
#include <QStringList>
#include <QThread>

#ifdef Q_OS_WIN
#    include <windows.h>
#endif

extern int qInitResources_launcher();

//------------------------------------------------------------------------------
/// Диагностика запуска надзирателя: строка в deploy\ai\radio_ctl.log.
/// Запись создаётся до QCoreApplication, поэтому каталог ищется вручную.
//------------------------------------------------------------------------------
static void ctl_log(const QString &text)
{
    QDir dir(QDir::currentPath());
    QString target;

    for (int level = 0; level < 6; ++level)
    {
        if (QFileInfo::exists(dir.absoluteFilePath(QStringLiteral("radio_dsp.py"))))
        {
            target = dir.absoluteFilePath(QStringLiteral("radio_ctl.log"));
            break;
        }
        if (!dir.cdUp())
        {
            break;
        }
    }

    QFile f(target.isEmpty() ? QStringLiteral("radio_ctl.log") : target);
    if (f.open(QIODevice::WriteOnly | QIODevice::Append))
    {
        f.write(QStringLiteral("%1 %2\n")
                .arg(QDateTime::currentDateTime().toString(Qt::ISODate), text)
                .toUtf8());
        f.close();
    }
}

namespace
{

// Относительные имена внутри каталога deploy\ai
const char *KILL_NAME   = "radio_service_kill";
const char *PID_NAME    = "radio_dsp.pid";
const char *CTL_NAME    = "radio_service_ctl.pid";
const char *PYTHON_NAME = "radio_python.txt";   // кэш найденного интерпретатора

// Рабочий интерпретатор проверяем по быстрой команде: заглушка Windows
// (WindowsApps\python.exe) запускается, но сразу завершается с ошибкой.
// Известные кандидаты хранят полный путь в кэше и не перепроверяются.
static bool g_probe_modules = true;

bool python_works(const QString &path)
{
    QString probe_path = path;
#ifdef Q_OS_WIN
    if (probe_path.endsWith(QStringLiteral("python.exe"), Qt::CaseInsensitive))
    {
        const QString pythonw = probe_path.left(probe_path.size() - 10)
                                + QStringLiteral("pythonw.exe");
        if (QFileInfo::exists(pythonw)) probe_path = pythonw;
    }
#endif
    if (probe_path.isEmpty() || !QFileInfo::exists(probe_path))
    {
        return false;
    }

    QProcess probe;
    configureQuietProcess(probe);
    probe.setProgram(probe_path);
    probe.setArguments(QStringList() << QStringLiteral("-c")
                                     << (g_probe_modules
                                         ? QStringLiteral("import sounddevice, numpy, faster_whisper, torch, omegaconf")
                                         : QStringLiteral("import sys; print(sys.version_info[0])")));
    probe.setProcessChannelMode(QProcess::MergedChannels);
    probe.start();
    if (!probe.waitForStarted(5000))
    {
        return false;
    }
    if (!probe.waitForFinished(15000))
    {
        probe.kill();
        probe.waitForFinished(1000);
        return false;
    }
    return probe.exitStatus() == QProcess::NormalExit && probe.exitCode() == 0;
}

//------------------------------------------------------------------------------
/// Известные места установки Python: пользовательский и системный профили,
/// версии от новых к старым. Путь через pythencore хранит версию в имени.
//------------------------------------------------------------------------------
QStringList known_python_candidates()
{
    QStringList result;
    const QStringList roots = {
        qEnvironmentVariable("LOCALAPPDATA"),
        qEnvironmentVariable("USERPROFILE") + QStringLiteral("/AppData/Local"),
        qEnvironmentVariable("ProgramFiles"),
        qEnvironmentVariable("ProgramFiles(x86)"),
    };

    const QStringList suffixes = {
        QStringLiteral("/Python/pythoncore-3.14-64/python.exe"),
        QStringLiteral("/Python/pythoncore-3.13-64/python.exe"),
        QStringLiteral("/Programs/Python/Python314/python.exe"),
        QStringLiteral("/Programs/Python/Python313/python.exe"),
        QStringLiteral("/Programs/Python/Python312/python.exe"),
        QStringLiteral("/Programs/Python/Python311/python.exe"),
    };

    for (const QString &root : roots)
    {
        if (root.isEmpty())
        {
            continue;
        }
        for (const QString &suffix : suffixes)
        {
            result << QDir::fromNativeSeparators(root + suffix);
        }
    }
    return result;
}

//------------------------------------------------------------------------------
/// Каталог deploy\ai: рабочий каталог (его задаёт лаунчер), иначе подняться
/// от текущего каталога и от exe (bin\..\deploy\ai).
//------------------------------------------------------------------------------
QString find_ai_dir()
{
    // Имя скрипта сервиса в каталоге deploy\ai
    static const QString script = QStringLiteral("radio_dsp.py");

    const QStringList starts = { QDir::currentPath(),
                                 QCoreApplication::applicationDirPath() };

    for (const QString &start : starts)
    {
        QDir dir(start);

        for (int level = 0; level < 6; ++level)
        {
            if (QFileInfo::exists(dir.absoluteFilePath(script)))
            {
                return dir.absolutePath();
            }
            if (!dir.cdUp())
            {
                break;
            }
        }
    }

    return QString();
}

//------------------------------------------------------------------------------
/// Записать строку диагностики в файл рядом с лаунчером
//------------------------------------------------------------------------------
static void append_log(const QString &path, const QString &text)
{
    QFile f(path);
    if (f.open(QIODevice::WriteOnly | QIODevice::Append))
    {
        f.write(QStringLiteral("%1 %2\n")
                .arg(QDateTime::currentDateTime().toString(Qt::ISODate), text)
                .toUtf8());
        f.close();
    }
}

//------------------------------------------------------------------------------
/// Интерпретатор Python для сервиса ДСП. Порядок: переменная RADIO_PYTHON,
/// venv в deploy\ai, кэш прошлого удачного поиска (radio_python.txt), затем
/// известные места установки, затем python из PATH. Каждый кандидат
/// проверяется запуском: без проверки заглушка WindowsApps\python.exe
/// молча роняет сервис.
//------------------------------------------------------------------------------
QString python_executable(const QString &ai_dir, QString *trace)
{
    const QByteArray override_path = qgetenv("RADIO_PYTHON");
    if (!override_path.isEmpty())
    {
        *trace = QStringLiteral("RADIO_PYTHON");
        return QString::fromLocal8Bit(override_path);
    }

    // Автономная поставка: сначала встроенный переносимый Python из
    // deploy\python (pythonw.exe, затем python.exe), и только потом venv,
    // кэш, системные установки и PATH.
    const QString portable_dir = QDir::cleanPath(
        QDir(ai_dir).absoluteFilePath(QStringLiteral("../python")));
    const QStringList portable_candidates = {
        QDir(portable_dir).absoluteFilePath(QStringLiteral("pythonw.exe")),
        QDir(portable_dir).absoluteFilePath(QStringLiteral("python.exe")),
    };
    for (const QString &candidate : portable_candidates)
    {
        if (QFileInfo::exists(candidate) && python_works(candidate))
        {
            *trace = QStringLiteral("portable %1").arg(candidate);
            return candidate;
        }
    }

    const QString venv_py = ai_dir + QStringLiteral("/.venv/Scripts/python.exe");
    if (python_works(venv_py))
    {
        *trace = QStringLiteral("venv");
        return venv_py;
    }

    // Каталог deploy\ai доступен на запись: храним найденный путь рядом
    const QString cache_path = ai_dir + QLatin1Char('/') + QString::fromLatin1(PYTHON_NAME);
    QString cached;
    {
        QFile f(cache_path);
        if (f.open(QIODevice::ReadOnly))
        {
            cached = QString::fromUtf8(f.readAll()).trimmed();
        }
    }
    if (python_works(cached))
    {
        *trace = QStringLiteral("cache %1").arg(cached);
        return cached;
    }

    // Известные места: полный путь уже задаёт нужный интерпретатор, а полный
    // импорт пакетов в них может идти десятки секунд (torch) - проверяем лишь
    // что Python запускается. Пакеты сервис проверит сам после старта.
    g_probe_modules = false;
    for (const QString &candidate : known_python_candidates())
    {
        if (python_works(candidate))
        {
            QFile f(cache_path);
            if (f.open(QIODevice::WriteOnly | QIODevice::Truncate))
            {
                f.write(candidate.toUtf8());
                f.close();
            }
            *trace = QStringLiteral("found %1").arg(candidate);
            g_probe_modules = true;
            return candidate;
        }
    }
    g_probe_modules = true;

    // Последняя попытка: python из PATH (если он рабочий)
    if (python_works(QStringLiteral("python")))
    {
        *trace = QStringLiteral("PATH python");
        return QStringLiteral("python");
    }

    *trace = QStringLiteral("not found");
    return QString();
}

//------------------------------------------------------------------------------
/// Записать/удалить текстовый файл с pid
//------------------------------------------------------------------------------
void write_pid_file(const QString &path, qint64 pid)
{
    QFile f(path);
    if (f.open(QIODevice::WriteOnly | QIODevice::Truncate))
    {
        f.write(QByteArray::number(pid));
        f.close();
    }
}

} // namespace

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
int run_radio_service_ctl()
{
    // Ресурсы лаунчера (иконки, переводы) при статической сборке в отдельном
    // объекте: инициализируем их один раз здесь (вызывается из main), чтобы
    // линкер не отбросил объект с qrc-ресурсами.
    qInitResources_launcher();
    ctl_log(QStringLiteral("ctl: enter, cwd=%1").arg(QDir::currentPath()));

    int argc = 0;
    char **argv = nullptr;
    QCoreApplication app(argc, argv);

    const QString ai_dir = find_ai_dir();
    ctl_log(QStringLiteral("ctl: ai_dir=%1").arg(ai_dir));
    if (ai_dir.isEmpty())
    {
        ctl_log(QStringLiteral("ctl: radio_dsp.py not found near cwd/exe, exit 2"));
        return 2;   // скрипт сервиса не найден - надзиратель завершается
    }

    // Журнал сервиса (radio.log) и надзирателя (radio_ctl.log) в одном каталоге
    const QString ui_state = ai_dir + QDir::separator() + QStringLiteral("radio.log");
    const QString ui_ctl   = ai_dir + QDir::separator() + QStringLiteral("radio_ctl.log");

    // kill-файл от ПРОШЛОГО запуска (аварийно закрытый лаунчер) не должен
    // завершать сервис сразу после старта - его создаёт только закрытие.
    const QString kill_path = ai_dir + QDir::separator() + QString::fromLatin1(KILL_NAME);
    if (QFileInfo::exists(kill_path))
    {
        QFile::remove(kill_path);
        ctl_log(QStringLiteral("ctl: stale radio_service_kill removed"));
    }

    QDir::setCurrent(ai_dir);

    QFile ctl_pid(ai_dir + QDir::separator() + QString::fromLatin1(CTL_NAME));
    write_pid_file(ctl_pid.fileName(), QCoreApplication::applicationPid());

    const QString pid_path  = ai_dir + QDir::separator() + QString::fromLatin1(PID_NAME);
    const QString script    = ai_dir + QDir::separator() + QStringLiteral("radio_dsp.py");

    QString python_trace;
    const QString python = python_executable(ai_dir, &python_trace);

    append_log(ui_ctl, QStringLiteral("ctl: python=%1 (%2) script=%3")
               .arg(python.isEmpty() ? QStringLiteral("<нет>") : python, python_trace, script));

    if (python.isEmpty())
    {
        QFile::remove(ctl_pid.fileName());
        return 3;   // рабочий Python не найден - см. radio_ctl.log
    }

    auto kill_requested = [&kill_path]()
    {
        return QFileInfo::exists(kill_path);
    };

    qint64 child_pid = 0;

    while (!kill_requested())
    {
        QProcess service;
        service.setProgram(python);
        QString python_program = python;
#ifdef Q_OS_WIN
        if (python_program.endsWith(QStringLiteral("python.exe"), Qt::CaseInsensitive))
        {
            const QString pythonw = python_program.left(python_program.size() - 10) + QStringLiteral("pythonw.exe");
            if (QFileInfo::exists(pythonw)) python_program = pythonw;
        }
#endif
        service.setProgram(python_program);
        service.setArguments(QStringList() << QStringLiteral("-u") << script);
        service.setWorkingDirectory(ai_dir);

        // Журнал сервиса - рядом, в deploy\ai\radio.log
        service.setStandardOutputFile(ui_state, QIODevice::Append);
        service.setStandardErrorFile (ui_state, QIODevice::Append);

        // Диагностика запуска надзирателя - отдельный журнал, чтобы ошибки
        // старта Python не терялись.
        append_log(ui_ctl, QStringLiteral("ctl: start %1 %2").arg(python_program, script));

#ifdef Q_OS_WIN
        service.setCreateProcessArgumentsModifier(
            [](QProcess::CreateProcessArguments *arguments)
            {
                arguments->flags &= ~CREATE_NEW_CONSOLE;
                arguments->flags |= CREATE_NO_WINDOW;
                arguments->startupInfo->dwFlags |= STARTF_USESHOWWINDOW;
                arguments->startupInfo->wShowWindow = SW_HIDE;
            });
#endif

        service.start();

        if (!service.waitForStarted(30000))
        {
            // Не удалось запустить Python: пишем причину и пауза, чтобы не «крутиться» зря
            append_log(ui_ctl, QStringLiteral("ctl: start failed: %1 (%2) \"%3\"")
                       .arg(service.errorString(), service.program(),
                            service.arguments().join(QLatin1Char(' '))));
            QThread::msleep(3000);
            continue;
        }

        child_pid = service.processId();
        write_pid_file(pid_path, child_pid);
        append_log(ui_ctl, QStringLiteral("ctl: python pid=%1").arg(child_pid));

        // Ждём сервис, периодически проверяя запрос завершения
        while (service.state() != QProcess::NotRunning)
        {
            if (kill_requested())
            {
                service.terminate();
                if (!service.waitForFinished(5000))
                {
                    service.kill();
                    service.waitForFinished(2000);
                }
                break;
            }

            QThread::msleep(300);
        }

        // Дождаться фактического завершения процесса (whisper освобождает
        // ресурсы не мгновенно): иначе следующий QProcess может не стартовать.
        service.waitForFinished(15000);

        child_pid = 0;
        QFile::remove(pid_path);

        if (kill_requested())
        {
            break;
        }

        // Сервис завершился сам (сбой): перезапускаем после паузы
        append_log(ui_ctl, QStringLiteral("ctl: python exited (code %1), restart in 2 s")
                   .arg(service.exitCode()));
        QThread::msleep(2000);
    }

    append_log(ui_ctl, QStringLiteral("ctl: kill requested, exit"));

    QFile::remove(kill_path);
    QFile::remove(pid_path);
    QFile::remove(ctl_pid.fileName());

    return 0;
}
