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
#include    <QPainterPath>
#include    <QTimer>
#include    <QScreen>
#include    <QGuiApplication>
#include    <QPropertyAnimation>
#include    <cmath>

#ifdef Q_OS_WIN
#    include <windows.h>
#endif

class MagistralSplash final : public QWidget
{
public:
    MagistralSplash() : QWidget(nullptr)
    {
        setWindowFlags(Qt::SplashScreen | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
        setAttribute(Qt::WA_TranslucentBackground);
        setFixedSize(560, 260);
        if (auto *screen = QGuiApplication::primaryScreen())
            move(screen->geometry().center() - rect().center());
        timer.setInterval(16);
        connect(&timer, &QTimer::timeout, this, [this]() {
            elapsed += 16;
            if (elapsed >= 2000) { timer.stop(); close(); return; }
            update();
        });
    }
    void start() { show(); timer.start(); }
protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const qreal fadeIn = qMin<qreal>(1.0, elapsed / 250.0);
        const qreal opacity = (elapsed > 1700 ? 1.0 - (elapsed - 1700) / 300.0 : 1.0) * fadeIn;
        setWindowOpacity(qMax<qreal>(0.0, opacity));
        p.setOpacity(opacity);
        p.setPen(QPen(QColor("#262E3B"), 1)); p.setBrush(QColor("#0D1117"));
        p.drawRoundedRect(QRectF(1, 1, 558, 258), 16, 16);
        const qreal intro = qMin<qreal>(1.0, elapsed / 450.0);
        p.setOpacity(opacity * intro);
        const QPixmap splashLogo(QStringLiteral(":/images/images/logo_splash.png"));
        if (!splashLogo.isNull())
        {
            const QRectF logoArea(72, 35 + (1-intro)*10, 416, 112);
            const QPixmap scaledLogo = splashLogo.scaled(
                logoArea.size().toSize(), Qt::KeepAspectRatio,
                Qt::SmoothTransformation);
            const QPointF logoPos(logoArea.center().x() - scaledLogo.width() / 2.0,
                                  logoArea.center().y() - scaledLogo.height() / 2.0);
            p.drawPixmap(logoPos, scaledLogo);
        }
        p.setOpacity(opacity); p.setPen(QPen(QColor("#354052"), 2));
        p.drawLine(QPointF(48, 212), QPointF(512, 212)); p.drawLine(QPointF(48, 224), QPointF(512, 224));
        for (int i = 0; i < 13; ++i) { const qreal x = 56 + i * 38; p.setPen(QPen(QColor("#262E3B"), 3)); p.drawLine(QPointF(x, 207), QPointF(x+5, 229)); }
        const qreal pulse = std::fmod(elapsed * 0.34, 464.0);
        p.setPen(QPen(QColor("#E2231A"), 4, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(QPointF(qMax<qreal>(48, 48+pulse-42), 218), QPointF(48+pulse, 218));
    }
private:
    QTimer timer; int elapsed = 0;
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
    splash.start();
    QTimer::singleShot(2000, &w, [&w, &splash]() {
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
