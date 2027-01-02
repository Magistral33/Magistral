//------------------------------------------------------------------------------
//
//      Russian Railway Simulator (RRS) launcer
//      (c) maisvendoo, 17/12/2018
//
//------------------------------------------------------------------------------
/*!
 * \file
 * \brief Russian Railway Simulator (RRS) launcer
 * \copyright maisvendoo
 * \author maisvendoo
 * \date 17/12/2018
 */

#include    "mainwindow.h"
#include    "magistral-brand.h"
#include    "magistral-brand-win.h"
#include    <QApplication>
#include    <QFont>
#include    <QTranslator>
#include    <crash-handler.h>
#include    <QCoreApplication>
#include    <QDateTime>
#include    <QDir>
#include    <QFile>
#include    <QFileInfo>
#include    <QProcess>
#include    "quiet-process.h"
#include    <QStringList>
#include    <QPainter>
#include    <QEasingCurve>
#include    <QVariantAnimation>
#include    <QScreen>
#include    <QGuiApplication>
#include    <QPropertyAnimation>

#ifdef Q_OS_WIN
#    include <windows.h>
#endif

class MagistralSplash final : public QWidget
{
public:
    MagistralSplash()
    {
        setWindowFlags(Qt::SplashScreen | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
        setAttribute(Qt::WA_TranslucentBackground);
        setFixedSize(640, 240);
        if (auto *screen = QGuiApplication::primaryScreen())
            move(screen->availableGeometry().center() - rect().center());

        // В оригинале поезд под буквами. Разрез проходит по прозрачной полосе.
        const QPixmap logo(QStringLiteral(":/images/logo_magistral_wide.png"));
        constexpr int splitY = 264;
        const qreal scale = 520.0 / logo.width();
        const QRectF target((width() - logo.width() * scale) / 2,
                            (height() - logo.height() * scale) / 2,
                            logo.width() * scale, logo.height() * scale);
        textRect = target;
        textRect.setHeight(splitY * scale);
        trainRect = target;
        trainRect.setTop(textRect.bottom());

        // Уменьшаем один раз с учётом плотности экрана, сохраняя исходные цвета.
        const int pixels = qRound(target.width() * devicePixelRatioF());
        letters = logo.copy(0, 0, logo.width(), splitY)
                      .scaledToWidth(pixels, Qt::SmoothTransformation);
        train = logo.copy(0, splitY, logo.width(), logo.height() - splitY)
                    .scaledToWidth(pixels, Qt::SmoothTransformation);

        timeline.setDuration(1550);
        timeline.setStartValue(0);
        timeline.setEndValue(timeline.duration());
        connect(&timeline, &QVariantAnimation::valueChanged, this, [this] { update(); });
    }

    QVariantAnimation timeline;

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
        p.setPen(QPen(QColor("#26282F"), 1));
        p.setBrush(QColor("#111215"));
        p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 16, 16);

        const int ms = timeline.currentTime();
        const qreal textProgress = qBound(0.0, ms / 750.0, 1.0);
        const qreal trainProgress = qBound(0.0, (ms - 550) / 800.0, 1.0);
        p.setOpacity(fade.valueForProgress(textProgress));
        p.drawPixmap(textRect.translated(0, 9 * (1 - movement.valueForProgress(textProgress))),
                     letters, letters.rect());
        p.setOpacity(fade.valueForProgress(trainProgress));
        p.drawPixmap(trainRect.translated(54 * (1 - movement.valueForProgress(trainProgress)), 0),
                     train, train.rect());
    }

private:
    QPixmap letters, train;
    QRectF textRect, trainRect;
    const QEasingCurve fade{QEasingCurve::InOutSine};
    const QEasingCurve movement{QEasingCurve::OutCubic};
};

/*!
 * \fn
 * \brief Entry point
 */
//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
#ifdef Q_OS_WIN
/// Найти deploy\ai (radio_dsp.py) от текущего каталога и от exe лаунчера
static QString find_ai_dir_for_log()
{
    const QStringList starts = { QDir::currentPath(),
                                 QDir(QCoreApplication::applicationFilePath()).absolutePath() };

    for (const QString &start : starts)
    {
        QDir dir(start);
        for (int level = 0; level < 6; ++level)
        {
            if (QFileInfo::exists(dir.absoluteFilePath(QStringLiteral("radio_dsp.py"))))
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

/// Резервный запуск сервиса ДСП: напрямую python -u radio_dsp.py без консоли.
/// Используется, если надзиратель --radio-service не поднял сервис за 6 с.
static void launch_radio_service_direct()
{
    const QString ai_dir = find_ai_dir_for_log();
    auto log_line = [&ai_dir](const QString &text)
    {
        QFile f(ai_dir.isEmpty() ? QStringLiteral("launcher-radio.log")
                                 : ai_dir + QStringLiteral("/radio_ctl.log"));
        if (f.open(QIODevice::WriteOnly | QIODevice::Append))
        {
            f.write(QStringLiteral("%1 launcher: %2\n")
                    .arg(QDateTime::currentDateTime().toString(Qt::ISODate), text)
                    .toUtf8());
            f.close();
        }
    };

    if (ai_dir.isEmpty())
    {
        log_line(QStringLiteral("direct start: radio_dsp.py not found"));
        return;
    }

    const QString script = ai_dir + QStringLiteral("/radio_dsp.py");
    QString python;
    if (!qgetenv("RADIO_PYTHON").isEmpty())
    {
        python = QString::fromLocal8Bit(qgetenv("RADIO_PYTHON"));
    }
    else
    {
        // Автономная поставка: сначала встроенный Python deploy\python.
        const QString portable_dir = QDir::cleanPath(
            QDir(ai_dir).absoluteFilePath(QStringLiteral("../python")));
        const QString portablew = QDir(portable_dir).absoluteFilePath(QStringLiteral("pythonw.exe"));
        const QString portable = QDir(portable_dir).absoluteFilePath(QStringLiteral("python.exe"));
        if (QFileInfo::exists(portablew)) python = portablew;
        else if (QFileInfo::exists(portable)) python = portable;
        else python = QStringLiteral("python");
    }
#ifdef Q_OS_WIN
    if (python == QStringLiteral("python")) python = QStringLiteral("pythonw.exe");
    else if (python.endsWith(QStringLiteral("python.exe"), Qt::CaseInsensitive))
    {
        const QString pythonw = python.left(python.size() - 10) + QStringLiteral("pythonw.exe");
        if (QFileInfo::exists(pythonw)) python = pythonw;
    }
#endif

    QProcess process;
    configureQuietProcess(process);
    process.setProgram(python);
    process.setArguments(QStringList() << QStringLiteral("-u") << script);
    process.setWorkingDirectory(ai_dir);
    qint64 pid = 0;
    const bool ok = process.startDetached(&pid);
    log_line(QStringLiteral("direct start: %1 %2 -> %3 (pid %4)")
             .arg(python, script, ok ? QStringLiteral("ok") : QStringLiteral("failed"))
             .arg(pid));
}
#endif

#ifdef Q_OS_WIN
/// Bring the already running launcher window to the foreground
static void activateExistingLauncher(const wchar_t *title)
{
    HWND hwnd = FindWindowW(nullptr, title);

    if (hwnd == nullptr)
    {
        return;
    }

    if (IsIconic(hwnd))
    {
        ShowWindow(hwnd, SW_RESTORE);
    }

    SetForegroundWindow(hwnd);
}
#endif

int main(int argc, char *argv[])
{
    // Режим надзирателя сервиса дежурного: лаунчер запускается с
    // --radio-service и не создаёт окно, а держит Python-сервис ДСП
    // (deploy\ai\radio_dsp.py) запущенным на время сессии рейса.
    // Проверяется до любых окон и мьютексов лаунчера.
    for (int i = 1; i < argc; ++i)
    {
        if (QString::fromLocal8Bit(argv[i]) == QStringLiteral("--radio-service"))
        {
            extern int run_radio_service_ctl();
            return run_radio_service_ctl();
        }

        // Резервный запуск сервиса без надзирателя (фоновый, по таймеру
        // лаунчера): python -u radio_dsp.py прямо в deploy\ai.
        if (QString::fromLocal8Bit(argv[i]) == QStringLiteral("--radio-direct"))
        {
#ifdef Q_OS_WIN
            launch_radio_service_direct();
#endif
            return 0;
        }
    }

    QDir::setCurrent(QFileInfo(QString::fromLocal8Bit(argv[0])).absolutePath());

#ifdef Q_OS_WIN
    // Все окна комплекса MAGISTRAL — в одну группу на панели задач Windows.
    // Вызывается до любых окон (Qt, viewer, route-map).
    // Все окна комплекса MAGISTRAL — в одну группу на панели задач Windows.
    // Вызывается до любых окон (Qt, viewer, route-map).
    setMagistralAppUserModelId();

    // Защита от второго экземпляра лаунчера: вместо нового окна выводим
    // на передний план уже открытый лаунчер. Мьютекс освобождается ОС
    // при завершении процесса.
    HANDLE single_instance_mutex = CreateMutexW(nullptr, TRUE, L"Local\\Magistral.RRS.Launcher");

    if (single_instance_mutex != nullptr && GetLastError() == ERROR_ALREADY_EXISTS)
    {
        activateExistingLauncher(MAGISTRAL_LAUNCHER_TITLE);
        CloseHandle(single_instance_mutex);
        return 0;
    }
#endif

    setup_crash_handler("../logs/launcher-crash.log");

    QApplication a(argc, argv);
    QFont appFont(QStringLiteral("Segoe UI"));
    appFont.setPixelSize(14);
    a.setFont(appFont);
    QTranslator translator;

    if (translator.load("launcher.ru_RU.qm", ":/translations/translations"))
    {
        a.installTranslator(&translator);
    }

    MainWindow w;
    MagistralSplash splash;
    w.setMinimumSize(1280, 760);
    w.setWindowOpacity(0.0);
    w.showMaximized();
    QObject::connect(&splash.timeline, &QVariantAnimation::finished, &w, [&w, &splash]() {
        splash.close();
        auto *fade = new QPropertyAnimation(&w, "windowOpacity", &w);
        fade->setDuration(300);
        fade->setStartValue(0.0);
        fade->setEndValue(1.0);
        fade->setEasingCurve(QEasingCurve::OutCubic);
        fade->start(QAbstractAnimation::DeleteWhenStopped);
        w.raise();
        w.activateWindow();
    });

    splash.show();
    splash.timeline.start();
    const int result = a.exec();

#ifdef Q_OS_WIN
    if (single_instance_mutex != nullptr)
    {
        ReleaseMutex(single_instance_mutex);
        CloseHandle(single_instance_mutex);
    }
#endif

    return result;
}
