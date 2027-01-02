//------------------------------------------------------------------------------
//
//      RSS launcher main window
//      (c) maisvendoo, 17/12/2018
//
//------------------------------------------------------------------------------
/*!
 * \file
 * \brief RSS launcher main window
 * \copyright maisvendoo
 * \author maisvendoo
 * \date 17/12/2018
 */

#include    "mainwindow.h"
#include    "datetime.h"
#include    "train-waypoint-widget.h"
#include    "ui_mainwindow.h"
#include    "ui_graphsettingswindow.h"

#include    <QPushButton>
#include    <QStyle>
#include    <QDir>
#include    <QThread>
#include    <QFile>
#include    <QDateTime>
#include    <QDirIterator>
#include    <QStringList>
#include    <QTextStream>
#include    <QSignalBlocker>
#include    <QComboBox>
#include    <QTimer>
#include    <QFileInfo>
#include    <QTreeWidget>
#include    <QTextBrowser>
#include    <QScrollBar>
#include    <QHBoxLayout>
#include    <QVBoxLayout>
#include    <QListWidget>
#include    <QPixmap>
#include    <QPainter>
#include    <QPainterPath>
#include    <QLinearGradient>
#include    <QDialog>
#include    <QDesktopServices>
#include    <QUrl>
#include    <QFrame>
#include    <QStyle>
#include    <QPalette>
#include    <QJsonDocument>
#include    <QJsonObject>
#include    <QJsonArray>
#include    <QRegularExpression>
#include    <QProgressBar>
#include    <QStylePainter>
#include    <QStyleOptionProgressBar>
#include    <QStandardPaths>
#include    <QInputDialog>
#include    <QSettings>
#include    <QToolButton>
#include    <QLocale>
#include    <QSignalBlocker>
#include    <QSaveFile>
#include <QDomDocument>
#include <QCryptographicHash>
#include <QDialog>
#include    <QRandomGenerator>
#include    <QClipboard>
#include    <QMessageBox>
#include    <functional>

#include    "filesystem.h"
#include    "CfgReader.h"
#include    "find-settings.h"

#include    "platform.h"
#include    "styles.h"

#include    "pdfviewer.h"
#include    "quiet-process.h"

#include    <system-diagnostic.h>
#include    <graphsettingswindow.h>

#include    "magistral-brand.h"
#include    "magistral-brand-win.h"

#ifdef Q_OS_WIN
#    ifndef WIN32_LEAN_AND_MEAN
#        define WIN32_LEAN_AND_MEAN
#    endif
#    ifndef NOMINMAX
#        define NOMINMAX
#    endif
#    include <windows.h>
#    include <tlhelp32.h>
#endif

//------------------------------------------------------------------------------
// Ярлык на рабочем столе: путь к launcher.xml, проверка/установка флага
// DesktopShortcutOffered и запуск deploy\Установить_ярлык_на_рабочий_стол.bat.
//------------------------------------------------------------------------------
static QString magistralDeployDir()
{
    return QDir::cleanPath(QDir(QCoreApplication::applicationDirPath())
                           .absoluteFilePath(QStringLiteral("..")));
}

static QString magistralLauncherXmlPath()
{
    return QDir(magistralDeployDir()).absoluteFilePath(QStringLiteral("cfg/launcher.xml"));
}

static QString magistralDesktopShortcutPath()
{
    const QString desktop = QStandardPaths::writableLocation(QStandardPaths::DesktopLocation);
    if (desktop.isEmpty())
        return QString();
    return QDir(desktop).absoluteFilePath(
        QString::fromUtf8("МАГИСТРАЛЬ — Тренажёр ТУ10М-001.lnk"));
}

static bool desktopShortcutOffered()
{
    QFile f(magistralLauncherXmlPath());
    if (!f.open(QIODevice::ReadOnly))
        return false;
    const QString xml = QString::fromUtf8(f.readAll());
    f.close();
    const QRegularExpression re(QStringLiteral(
        "<DesktopShortcutOffered>\\s*1\\s*</DesktopShortcutOffered>"));
    return re.match(xml).hasMatch();
}

static void markDesktopShortcutOffered()
{
    const QString path = magistralLauncherXmlPath();
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return;
    QString xml = QString::fromUtf8(f.readAll());
    f.close();
    const QRegularExpression re(QStringLiteral(
        "<DesktopShortcutOffered>\\s*[^<]*\\s*</DesktopShortcutOffered>"));
    if (re.match(xml).hasMatch())
    {
        xml.replace(re, QStringLiteral("<DesktopShortcutOffered>1</DesktopShortcutOffered>"));
    }
    else if (xml.contains(QStringLiteral("</Launcher>")))
    {
        xml.replace(QStringLiteral("</Launcher>"),
                    QStringLiteral("        <DesktopShortcutOffered>1</DesktopShortcutOffered>\n    </Launcher>"));
    }
    else
    {
        return;
    }
    QSaveFile out(path);
    if (out.open(QIODevice::WriteOnly))
    {
        out.write(xml.toUtf8());
        out.commit();
    }
}

static bool createDesktopShortcut(QString *error)
{
    const QString deploy = magistralDeployDir();
    const QString script = QDir(deploy).absoluteFilePath(
        QString::fromUtf8("Установить_ярлык_на_рабочий_стол.bat"));
    if (!QFileInfo::exists(script))
    {
        if (error) *error = QString::fromUtf8(
            "Не найден сценарий создания ярлыка: ") + QDir::toNativeSeparators(script);
        return false;
    }
    QProcess cmd;
    configureQuietProcess(cmd);
    cmd.setWorkingDirectory(deploy);
    cmd.setProgram(QStringLiteral("cmd.exe"));
    cmd.setArguments(QStringList() << QStringLiteral("/c") << script);
    cmd.start();
    if (!cmd.waitForStarted(5000))
    {
        if (error) *error = QString::fromUtf8("Не удалось запустить сценарий создания ярлыка.");
        return false;
    }
    if (!cmd.waitForFinished(15000))
    {
        cmd.kill();
        if (error) *error = QString::fromUtf8("Сценарий создания ярлыка не завершился вовремя.");
        return false;
    }
    if (cmd.exitStatus() != QProcess::NormalExit || cmd.exitCode() != 0)
    {
        if (error) *error = QString::fromUtf8("Не удалось создать ярлык на рабочем столе.");
        return false;
    }
    return true;
}

const   QString MainWindow::WIDTH = "Width";
const   QString MainWindow::HEIGHT = "Height";
const   QString MainWindow::FULLSCREEN = "FullScreen";
const   QString MainWindow::FOV_Y = "FovY";
const   QString MainWindow::ZNEAR = "zNear";
const   QString MainWindow::ZFAR = "zFar";
const   QString MainWindow::SCREEN_NUM = "ScreenNumber";
const   QString MainWindow::WIN_DECOR = "WindowDecoration";
const   QString MainWindow::DOUBLE_BUFF = "DoubleBuffer";
const   QString MainWindow::VSYNC = "VSync";
const   QString MainWindow::NOTIFY_LEVEL = "NofifyLevel";
const   QString MainWindow::VIEW_DIST = "ViewDistance";
const   QString MainWindow::MAX_FPS = "MaxFPS";
const   QString MainWindow::PHYSICAL_DEVICE = "PhysicalDevice";
const   QString MainWindow::PHYSICAL_DEVICE_VENDOR_ID = "PhysicalDeviceVendorID";
const   QString MainWindow::PHYSICAL_DEVICE_DEVICE_ID = "PhysicalDeviceDeviceID";
const   QString MainWindow::SAMPLES = "Samples";
const   QString MainWindow::DEPTH_FORMAT = "depthFormat";
const   QString MainWindow::SHADOW = "Shadow";
const   QString MainWindow::SHADOWS_PRESET = "ShadowsPreset";
const   QString MainWindow::SHADOW_DISTANCE = "ShadowDistance";
const   QString MainWindow::SHADOW_CASCADE = "ShadowCascade";
const   QString MainWindow::SHADOW_RESOLUTION = "ShadowResolution";
// Необязательный диспетчерский путевой планшет при старте сеанса (по умолчанию выключен)
const   QString MainWindow::START_WITH_ROUTE_MAP = "StartWithRouteMap";


const   QString MainWindow::STARTUP_SCN_SUBDIR = "startup";
const   QString MainWindow::AUTO_START_VIEWER = "AutoStartViewer";
const   QString MainWindow::AUTO_START_ROUTE_MAP = "AutoStartRouteMap";

// Время начала учебного рейса: по умолчанию 14:00 (ясное дневное освещение)
static constexpr int MAGISTRAL_START_HOUR = 14;

// Единственный маршрут в списке «Одиночной игры»: «Центральная детская
// железная дорога» (техническая папка маршрута — volgodonskaya-salsk)
static const QString kOnlyRouteDirName = QStringLiteral("volgodonskaya-salsk");

// Единственный поезд в списке «Одиночной игры»: ТУ10М-001 (им. Фадеева),
// конфиг tu10-test.xml
static const QString kOnlyTrainConfigName = QStringLiteral("tu10-test");

// Единственный сценарий в выпадающем списке «Сценарий»
static const QString kOnlyScenarioName = QStringLiteral("magistral-tu10");

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
static void repolish(QWidget *widget)
{
    widget->style()->unpolish(widget);
    widget->style()->polish(widget);
    widget->update();
}

#ifdef Q_OS_WIN
//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
/// Принудительно завершает процессы с указанным именем (viewer.exe, simulator.exe)
/// на случай процессов, запущенных вне учёта QProcess (прошлый запуск, аварийно закрытый лаунчер).
static void terminateProcessesByName(const QString &exeName)
{
    const DWORD current_pid = GetCurrentProcessId();

    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);

    if (snapshot == INVALID_HANDLE_VALUE)
    {
        return;
    }

    PROCESSENTRY32W pe = {};
    pe.dwSize = sizeof(PROCESSENTRY32W);

    if (Process32FirstW(snapshot, &pe))
    {
        do
        {
            if (pe.th32ProcessID == current_pid)
            {
                continue;
            }

            if (QString::fromWCharArray(pe.szExeFile).compare(exeName, Qt::CaseInsensitive) != 0)
            {
                continue;
            }

            // Только процессы из каталога текущего лаунчера (deploy\bin):
            // посторонние копии приложения не затрагиваются.
            {
                HANDLE q = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pe.th32ProcessID);
                if (q == nullptr)
                    continue;
                wchar_t img[MAX_PATH * 4] = { 0 };
                DWORD img_len = static_cast<DWORD>(sizeof(img) / sizeof(img[0]));
                const bool got = QueryFullProcessImageNameW(q, 0, img, &img_len) != 0;
                CloseHandle(q);
                if (!got)
                    continue;
                const QString dir = QDir::cleanPath(
                    QFileInfo(QString::fromWCharArray(img, img_len)).absolutePath());
                if (dir.compare(QDir::cleanPath(QCoreApplication::applicationDirPath()),
                                Qt::CaseInsensitive) != 0)
                    continue;
            }

            HANDLE proc = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, pe.th32ProcessID);

            if (proc == nullptr)
            {
                continue;
            }

            TerminateProcess(proc, 0);
            WaitForSingleObject(proc, 3000);
            CloseHandle(proc);
        } while (Process32NextW(snapshot, &pe));
    }

    CloseHandle(snapshot);
}
#endif

//------------------------------------------------------------------------------
// Баннер сайта magistral-project.ru: путь к site_banner.png рядом с
// launcher.exe (deploy\bin) или в deploy. Файл ищется вверх от каталога exe.
//------------------------------------------------------------------------------
QString MainWindow::profileSiteBannerPath() const
{
    const QStringList starts = { QCoreApplication::applicationDirPath(),
                                 QDir::currentPath() };

    for (const QString &start : starts)
    {
        QDir dir(start);
        for (int level = 0; level < 4; ++level)
        {
            // deploy\bin\site_banner.png - рядом с launcher.exe
            const QString near_exe = dir.absoluteFilePath(QStringLiteral("site_banner.png"));
            if (QFileInfo::exists(near_exe))
            {
                return QDir::cleanPath(near_exe);
            }
            // deploy\site_banner.png - уровнем выше каталога exe
            const QString in_deploy =
                QDir::cleanPath(dir.absoluteFilePath(QStringLiteral("../site_banner.png")));
            if (QFileInfo::exists(in_deploy))
            {
                return in_deploy;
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
// Загрузка баннера при старте лаунчера. Сам баннер масштабируется в
// paintEvent по размеру правого блока (SmoothTransformation, пропорции).
//------------------------------------------------------------------------------
void MainWindow::loadProfileSiteBanner()
{
    profileSiteBanner = QPixmap(profileSiteBannerPath());

    if (ui->pbProfileSiteBanner == nullptr)
    {
        return;
    }

    if (!profileSiteBanner.isNull())
    {
        ui->pbProfileSiteBanner->setToolTip(tr("Открыть сайт magistral-project.ru"));
    }
    else
    {
        ui->pbProfileSiteBanner->setToolTip(
            tr("Сайт magistral-project.ru\nПоложите site_banner.png в папку deploy\\bin, "
               "чтобы заменить баннер"));
    }
    ui->pbProfileSiteBanner->update();
}

//------------------------------------------------------------------------------
// Клик по баннеру: сайт проекта открывается в браузере пользователя
//------------------------------------------------------------------------------
void MainWindow::openProfileSite()
{
    QDesktopServices::openUrl(QUrl(QStringLiteral("https://magistral-project.ru")));
}

//------------------------------------------------------------------------------
// Баннер - QPushButton без текста: перехватываем Paint (картинка или тёмная
// заглушка со скруглением 10 px) и нажатия (клик в любом месте - сайт).
//------------------------------------------------------------------------------
bool MainWindow::eventFilter(QObject *watched, QEvent *event)
{
    if (watched != nullptr
        && watched->objectName() == QStringLiteral("profileReportOverlay"))
    {
        if (event->type() == QEvent::KeyPress
            && static_cast<QKeyEvent *>(event)->key() == Qt::Key_Escape)
        {
            watched->deleteLater();
            return true;
        }
        if (event->type() == QEvent::MouseButtonPress)
        {
            watched->deleteLater();
            return true;
        }
    }

    for (RankPhotoCard *photo_card : rankPhotos)
    {
        if (photo_card != nullptr && watched == photo_card)
        {
            auto *overlay = photo_card->findChild<QWidget *>(
                QStringLiteral("rankHoverOverlay"));
            if (overlay != nullptr)
            {
                if (event->type() == QEvent::Resize)
                    overlay->setGeometry(photo_card->rect());
                else if (event->type() == QEvent::Enter)
                {
                    overlay->setGeometry(photo_card->rect());
                    overlay->show();
                    overlay->raise();
                }
                else if (event->type() == QEvent::Leave)
                    overlay->hide();
            }
            return QMainWindow::eventFilter(watched, event);
        }
    }

    // Имя и Фамилия в шапке удостоверения: клик - ввод нового имени
    if (watched == ui->lblProfileRank)
    {
        switch (event->type())
        {
            case QEvent::MouseButtonRelease:
            {
                auto *mouse = static_cast<QMouseEvent *>(event);
                if (mouse->button() == Qt::LeftButton
                    && ui->lblProfileRank->rect().contains(mouse->pos()))
                {
                    editProfileDriverName();
                    return true;
                }
                break;
            }

            case QEvent::KeyPress:
            {
                auto *key = static_cast<QKeyEvent *>(event);
                if (key->key() == Qt::Key_Space || key->key() == Qt::Key_Return
                    || key->key() == Qt::Key_Enter)
                {
                    editProfileDriverName();
                    return true;
                }
                break;
            }

            default:
                break;
        }

        return QMainWindow::eventFilter(watched, event);
    }

    // Полоска прогресса званий: после стандартной отрисовки - разделители
    // на три равных сегмента (0-33.3%, 33.3-66.6%, 66.6-100%)
    if (watched == rankProgress)
    {
        if (event->type() == QEvent::Paint)
        {
            paintRankProgressBar();
            return true;
        }
        return QMainWindow::eventFilter(watched, event);
    }

    if (watched != ui->pbProfileSiteBanner)
    {
        return QMainWindow::eventFilter(watched, event);
    }

    QPushButton *banner = ui->pbProfileSiteBanner;

    switch (event->type())
    {
        case QEvent::Paint:
        {
            QPainter painter(banner);
            painter.setRenderHint(QPainter::Antialiasing, true);
            painter.setRenderHint(QPainter::SmoothPixmapTransform, true);

            // Скруглённые углы 10 px, как у остальных карточек вкладки
            const QRectF rect(QRectF(banner->rect()).adjusted(1.0, 1.0, -1.0, -1.0));
            QPainterPath clip;
            clip.addRoundedRect(rect, 10.0, 10.0);
            painter.setClipPath(clip);

            painter.fillRect(rect, QColor(QStringLiteral("#12161C")));

            if (!profileSiteBanner.isNull())
            {
                // Масштаб с сохранением пропорций (Qt::SmoothTransformation),
                // картинка по центру блока
                const QPixmap scaled = profileSiteBanner.scaled(
                    rect.size().toSize(), Qt::KeepAspectRatio,
                    Qt::SmoothTransformation);
                const QPointF pos(rect.center().x() - scaled.width() / 2.0,
                                  rect.center().y() - scaled.height() / 2.0);
                painter.drawPixmap(pos, scaled);
            }
            else
            {
                // Заглушка в стиле magistral-project.ru
                QLinearGradient bg(rect.topLeft(), rect.bottomRight());
                bg.setColorAt(0.0, QColor(QStringLiteral("#161A20")));
                bg.setColorAt(1.0, QColor(QStringLiteral("#0E1014")));
                painter.fillPath(clip, bg);

                QFont logo_font = banner->font();
                logo_font.setPointSizeF(24.0);
                logo_font.setBold(true);
                logo_font.setLetterSpacing(QFont::AbsoluteSpacing, 3.0);
                painter.setFont(logo_font);
                painter.setPen(QColor(QStringLiteral("#E2231A")));
                painter.drawText(rect.adjusted(28, 0, -28, 0),
                                 Qt::AlignLeft | Qt::AlignVCenter,
                                 QStringLiteral("MAGISTRAL"));

                QFont sub_font = banner->font();
                sub_font.setPointSizeF(12.0);
                painter.setFont(sub_font);
                painter.setPen(QColor(QStringLiteral("#C9D1DC")));
                painter.drawText(rect.adjusted(28, 34, -28, 0),
                                 Qt::AlignLeft | Qt::AlignVCenter,
                                 tr("Цифровая железная дорога · сайт проекта"));

                painter.setPen(QColor(QStringLiteral("#98A2B3")));
                painter.drawText(rect.adjusted(28, 0, -28, -26),
                                 Qt::AlignLeft | Qt::AlignBottom,
                                 QStringLiteral("magistral-project.ru  →"));
            }

            painter.setClipping(false);

            // Тонкая нейтральная рамка карточки
            painter.setBrush(Qt::NoBrush);
            painter.setPen(QPen(QColor(QStringLiteral("#262C36")), 1.0));
            painter.drawRoundedRect(rect, 10.0, 10.0);
            return true;
        }

        case QEvent::MouseButtonRelease:
        {
            auto *mouse = static_cast<QMouseEvent *>(event);
            if (mouse->button() == Qt::LeftButton && banner->rect().contains(mouse->pos()))
            {
                openProfileSite();
                return true;
            }
            break;
        }

        case QEvent::KeyPress:
        {
            auto *key = static_cast<QKeyEvent *>(event);
            if (key->key() == Qt::Key_Space || key->key() == Qt::Key_Return
                || key->key() == Qt::Key_Enter)
            {
                openProfileSite();
                return true;
            }
            break;
        }

        default:
            break;
    }

    return QMainWindow::eventFilter(watched, event);
}

//------------------------------------------------------------------------------
// Интерпретатор Python для сервиса ДСП (deploy\ai\radio_dsp.py).
// Используется интерпретатор, на котором сервис проверен (он же запускает
// radio_dsp.py вручную); переопределяется переменной RADIO_PYTHON.
//------------------------------------------------------------------------------
QString radioPythonExecutable()
{
    const QByteArray override_path = qgetenv("RADIO_PYTHON");
    if (!override_path.isEmpty())
    {
        return QString::fromLocal8Bit(override_path);
    }

    // deploy\ai относительно launcher.exe (deploy\bin -> deploy\ai).
    const QString ai_dir = QDir::cleanPath(
        QDir(QCoreApplication::applicationDirPath())
            .absoluteFilePath(QStringLiteral("../ai")));
    const QString cache_path = ai_dir + QStringLiteral("/radio_python.txt");

    auto remember = [&cache_path](const QString &path)
    {
        QFile f(cache_path);
        if (f.open(QIODevice::WriteOnly | QIODevice::Truncate))
        {
            f.write(path.toUtf8());
            f.close();
        }
    };

    // Автономная поставка: встроенный переносимый Python deploy\python
    // имеет наивысший приоритет до кэша, venv и системных путей.
    const QString portable_dir = QDir::cleanPath(
        QDir(ai_dir).absoluteFilePath(QStringLiteral("../python")));
    const QStringList portable_candidates = {
        QDir(portable_dir).absoluteFilePath(QStringLiteral("pythonw.exe")),
        QDir(portable_dir).absoluteFilePath(QStringLiteral("python.exe")),
    };
    for (const QString &candidate : portable_candidates)
    {
        if (QFileInfo::exists(candidate))
        {
            remember(candidate);
            return candidate;
        }
    }

    // Кэш рядом с сервисом (только если записанный интерпретатор ещё есть).
    QFile cache(cache_path);
    if (cache.open(QIODevice::ReadOnly))
    {
        const QString cached = QString::fromUtf8(cache.readAll()).trimmed();
        cache.close();
        if (!cached.isEmpty() && QFileInfo::exists(cached))
        {
            return cached;
        }
    }

    // Без проверки импорта пакетов (импорт torch идёт секунды - кнопка
    // «Запуск» не должна ждать): важно лишь, что файл интерпретатора есть.
    // Пути не привязаны к конкретному пользователю: venv поставки, затем
    // стандартные места установки Python для текущего профиля/системы и PATH.
    QStringList candidates;
    candidates << QDir(ai_dir).absoluteFilePath(QStringLiteral(".venv/Scripts/python.exe"))
               << QDir(ai_dir).absoluteFilePath(QStringLiteral("venv/Scripts/python.exe"));

    const QString local = QString::fromLocal8Bit(qgetenv("LOCALAPPDATA"));
    const QString profile = QString::fromLocal8Bit(qgetenv("USERPROFILE"));
    const QString pf = QString::fromLocal8Bit(qgetenv("ProgramFiles"));
    const QString pf86 = QString::fromLocal8Bit(qgetenv("ProgramFiles(x86)"));
    const QStringList versions = { QStringLiteral("3.14"), QStringLiteral("3.13"),
                                   QStringLiteral("3.12"), QStringLiteral("3.11"),
                                   QStringLiteral("3.10") };
    for (const QString &root : { local, profile + QStringLiteral("/AppData/Local"), pf, pf86 })
    {
        if (root.isEmpty())
        {
            continue;
        }
        for (const QString &v : versions)
        {
            QString short_v = v;
            short_v.remove(QLatin1Char('.'));
            candidates << QDir(root).absoluteFilePath(
                              QStringLiteral("Python/pythoncore-%1-64/python.exe").arg(v))
                       << QDir(root).absoluteFilePath(
                              QStringLiteral("Programs/Python/Python%1/python.exe").arg(short_v));
        }
    }

    const QString path_python = QStandardPaths::findExecutable(QStringLiteral("python"));
    if (!path_python.isEmpty())
    {
        candidates << path_python;
    }

    for (const QString &candidate : candidates)
    {
        if (QFileInfo::exists(candidate))
        {
            remember(candidate);
            return candidate;
        }
    }

    return QStringLiteral("python");
}

//------------------------------------------------------------------------------
// Каталог обмена с ИИ-инструктором: то же deploy\ai, что и у сервиса ДСП.
// Ищем вверх от каталога exe лаунчера (deploy\bin), от рабочего каталога и от
// корня маршрутов, чтобы путь не зависел от способа запуска launcher.exe.
//------------------------------------------------------------------------------
QString instructorAIDir()
{
    const QStringList starts = { QCoreApplication::applicationDirPath(),
                                 QDir::currentPath(),
                                 QDir(QString::fromStdString(
                                          FileSystem::getInstance().getRouteRootDir())).absolutePath() };

    for (const QString &start : starts)
    {
        QDir dir(start);
        for (int level = 0; level < 6; ++level)
        {
            if (QFileInfo::exists(dir.absoluteFilePath(QStringLiteral("ai/instructor.py"))))
            {
                return QDir::cleanPath(dir.absoluteFilePath(QStringLiteral("ai")));
            }
            if (!dir.cdUp())
            {
                break;
            }
        }
    }

    return QDir::cleanPath(QDir(QCoreApplication::applicationDirPath())
                           .absoluteFilePath(QStringLiteral("../ai")));
}

//------------------------------------------------------------------------------
// Запись ошибки запуска инструктора: deploy\ai\instructor.log (как сервис
// ДСП пишет в radio_ctl.log, только со своей меткой).
//------------------------------------------------------------------------------
static void instructorLog(const QString &ai_dir, const QString &text)
{
    QFile f(ai_dir + QStringLiteral("/instructor.log"));
    if (f.open(QIODevice::WriteOnly | QIODevice::Append))
    {
        f.write(QStringLiteral("%1 launcher: %2\n")
                .arg(QDateTime::currentDateTime().toString(Qt::ISODate), text)
                .toUtf8());
        f.close();
    }
}

//------------------------------------------------------------------------------
// Сервис ДСП уже работает? Смотрим radio_dsp.pid и проверяем, что процесс с
// этим номером жив (иначе pid остался от аварийно закрытой сессии).
//------------------------------------------------------------------------------
static bool radioPidAlive(const QString &pid_path)
{
#ifdef Q_OS_WIN
    QFile f(pid_path);
    if (!f.open(QIODevice::ReadOnly))
    {
        return false;
    }
    const QString text = QString::fromUtf8(f.readAll()).trimmed();
    f.close();

    bool ok = false;
    const DWORD pid = static_cast<DWORD>(text.toULongLong(&ok));
    if (!ok || pid == 0)
    {
        return false;
    }

    HANDLE proc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (proc == nullptr)
    {
        return false;
    }
    DWORD code = 0;
    const bool alive = GetExitCodeProcess(proc, &code) && code == STILL_ACTIVE;
    CloseHandle(proc);
    return alive;
#else
    (void)pid_path;
    return false;
#endif
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
MainWindow::MainWindow(QWidget *parent) : QMainWindow(parent)
    , ui(new Ui::MainWindow)
{
    ui->setupUi(this);
    setMinimumSize(1280, 760);

    tbActiveTrains = new QToolBox(this);
    int idx_before_last = ui->vblActiveTrainsLayout->count() - 1;
    ui->vblActiveTrainsLayout->insertWidget(idx_before_last, tbActiveTrains);

    init();

    connect(ui->lwRoutes, &QListWidget::itemSelectionChanged,
            this, &MainWindow::slotRouteSelection);

    // Маршрут уже выбран в init() (сигнал тогда ещё не был подключён):
    // вручную применяем выбор, чтобы поезда и сценарии загрузились сразу
    slotRouteSelection();

    connect(ui->lwTrains, &QListWidget::itemSelectionChanged,
            this, &MainWindow::slotTrainSelection);

    // Единственный поезд (ТУ10М-001) выбирается сразу: загружаются описание,
    // сценарий и 3D-модель в правом окне
    if (ui->lwTrains->count() > 0)
    {
        ui->lwTrains->setCurrentRow(0);
        slotTrainSelection();
    }

    connect(ui->pbStartServer, &QPushButton::pressed,
            this, &MainWindow::slotStartServerPressed);

    connect(&simulatorProc, &QProcess::started,
            this, &MainWindow::slotSimulatorStarted);

    connect(&viewerProc, &QProcess::started,
            this, &MainWindow::slotViewerStarted);

    connect(&mapProc, &QProcess::started,
            this, &MainWindow::slotMapStarted);

    connect(&simulatorProc, &QProcess::finished,
            this, &MainWindow::slotSimulatorFinished);

    connect(&viewerProc, &QProcess::finished,
            this, &MainWindow::slotViewerFinished);

    connect(&mapProc, &QProcess::finished,
            this, &MainWindow::slotMapFinished);

    // Ошибки запуска дочерних процессов не должны оставлять лаунчер «молча
    // висеть» в состоянии ожидания: сообщаем пользователю о причине.
    auto showStartError = [this](QProcess *proc, const QString &exe_name)
    {
        connect(proc, &QProcess::errorOccurred, this,
                [this, exe_name](QProcess::ProcessError error)
        {
            if (error == QProcess::FailedToStart)
            {
                ui->tbScenarioDescription->setMarkdown(
                    QStringLiteral("**Не удалось запустить %1.** Проверьте наличие файла "
                                   "в deploy\\bin и установленные зависимости.")
                        .arg(exe_name));
            }
        });
    };
    showStartError(&simulatorProc, QStringLiteral("simulator.exe"));
    showStartError(&viewerProc, QStringLiteral("viewer.exe"));
    showStartError(&mapProc, QStringLiteral("route-map.exe"));

    // --- Вкладка «Профиль»: баннер сайта и журнал поездок ---
    // Баннер magistral-project.ru: картинка рисуется в paintEvent кнопки,
    // клик в любое место открывает сайт в браузере пользователя
    ui->pbProfileSiteBanner->installEventFilter(this);

    // Имя и Фамилия в шапке удостоверения: клик по заголовку или карандашу
    // открывает окно ввода и сохраняет driver_name в profile_history.json
    ui->lblProfileRank->setStyleSheet(QStringLiteral(
        "color:#F1F5F9;font-size:22px;font-weight:600;"));
    ui->lblProfileRank->setCursor(Qt::ArrowCursor);
    ui->lblProfileRank->setToolTip(tr("Нажмите, чтобы изменить Имя и Фамилию"));
    ui->lblProfileRank->installEventFilter(this);

    // Верхняя секция профиля: левая карточка и баннер справа строго
    // 50% / 50%, без фиксации максимальной ширины. Высота секции - 320 px,
    // чтобы внутри левой карточки не оставалось пустого тёмного поля.
    ui->profileCandidateCard->setSizePolicy(QSizePolicy::Expanding,
                                            QSizePolicy::Expanding);
    ui->profileGradeCard->setSizePolicy(QSizePolicy::Expanding,
                                        QSizePolicy::Expanding);
    ui->profileCandidateCard->setMaximumHeight(320);
    ui->profileGradeCard->setMaximumHeight(320);
    ui->profileTopRow->setStretch(0, 1);
    ui->profileTopRow->setStretch(1, 1);

    // История выездов: внешние контейнеры и viewport прозрачны и без рамок,
    // а сама история занимает всю оставшуюся высоту страницы до нижнего края
    // окна (без нижнего addStretch и без фиксированной/максимальной высоты).
    ui->profileScroll->setWidgetResizable(true);
    ui->profileScroll->setFrameShape(QFrame::NoFrame);
    ui->profileScroll->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    if (ui->profileScroll->viewport() != nullptr)
    {
        ui->profileScroll->viewport()->setAutoFillBackground(false);
    }
    ui->profileScrollContent->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    ui->profileScrollContent->setAutoFillBackground(false);

    ui->profileJournalCard->setFrameShape(QFrame::NoFrame);
    ui->profileJournalCard->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    ui->profileJournalCard->setMaximumHeight(QWIDGETSIZE_MAX);
    ui->profileLayout->setStretch(ui->profileLayout->indexOf(ui->profileJournalCard), 1);

    ui->frmProfileJournalBody->setFrameShape(QFrame::NoFrame);
    ui->frmProfileJournalBody->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    ui->frmProfileJournalBody->setMaximumHeight(QWIDGETSIZE_MAX);
    if (auto *journal_layout = qobject_cast<QVBoxLayout *>(ui->profileJournalCard->layout()))
    {
        journal_layout->setStretch(journal_layout->indexOf(ui->frmProfileJournalBody), 1);
    }
    ui->lwProfileJournal->setFrameShape(QFrame::NoFrame);
    ui->lwProfileJournal->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    ui->lwProfileJournal->setMinimumHeight(0);
    ui->lwProfileJournal->setSizeAdjustPolicy(QAbstractScrollArea::AdjustIgnored);
    ui->lwProfileJournal->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    ui->lwProfileJournal->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    if (ui->lwProfileJournal->viewport() != nullptr)
    {
        ui->lwProfileJournal->viewport()->setAutoFillBackground(false);
    }
    ui->lwProfileJournal->setSpacing(8);

    // KPI-карточки профиля: компактная фиксированная высота, чтобы при
    // развёрнутом окне они не растягивались на пол-экрана по вертикали.
    for (QFrame *kpi : { ui->frmProfileKpi1, ui->frmProfileKpi2,
                         ui->frmProfileKpi3, ui->frmProfileKpi4 })
    {
        kpi->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        kpi->setFixedHeight(76);
    }
    // Нижнего addStretch у страницы профиля нет: растяжимая история выездов
    // сама забирает всё оставшееся место до нижнего края.

    // Кнопка-приглашение «Перейти к запуску рейса →» открывает «Одиночную игру»
    connect(ui->pbProfileLaunchTrip, &QPushButton::clicked, this, [this]()
    {
        ui->twMain->setCurrentWidget(ui->tab_local_server);
    });

    connect(&instructorProc, &QProcess::finished,
            this, &MainWindow::slotInstructorFinished);
    instructorProc.setProcessChannelMode(QProcess::ForwardedChannels);
    configureQuietProcess(simulatorProc);
    configureQuietProcess(instructorProc);
    configureQuietProcess(radioProc);
    configureGuiProcess(viewerProc);
    configureGuiProcess(mapProc);

    // Вкладка «Сетевая игра» убрана из интерфейса: её виджеты
    // (список серверов, адрес, порт, имя, сохранение) больше не существуют
    // в mainwindow.ui. Сетевой запуск остаётся в коде (local = false),
    // но из главного окна недоступен.

    setFocusPolicy(Qt::ClickFocus);

    loadSettingsGUI();

    loadConfig();
    setStyleSheet(styleSheet() + QStringLiteral(
        "\nMainWindow,QWidget{font-family:'Segoe UI';font-size:14px;}"
        "QGroupBox{font-size:16px;font-weight:600;}"
        "QLabel[role='caption'],QLabel[brandRole='caption']{font-size:14px;font-weight:600;}"));

    QIcon icon(":/images/images/MAGISTRAL_logo.png");
    setWindowIcon(icon);

#ifdef Q_OS_WIN
    // Единый брендинг: AppUserModelID задаётся и здесь (до показа окна),
    // заголовок — общий для всей задачи лаунчера.
    setMagistralAppUserModelId();
    setWindowTitle(QString::fromWCharArray(MAGISTRAL_LAUNCHER_TITLE));
#endif

    ui->pbStartServer->setEnabled(false);
    is_start_button_to_stop_server = false;

    // Маршрут, поезд и сценарий уже выбраны автоматически в init(), их слоты
    // отработали до этой строки — а строка выше их результат затирала.
    // Применяем выбор ещё раз уже здесь и принудительно включаем «Запуск»:
    // при старте лаунчера кнопка сразу ярко-красная и готова к нажатию.
    slotTrainSelection();
    slotOnScenarioSelection(ui->cbScenario->currentIndex());
    if (!selectedRouteDirName.isEmpty() && selected_scenario_idx >= 0)
    {
        ui->pbStartServer->setEnabled(true);
    }

    // Строка меню больше не нужна: «Настройки» переехали кнопкой в строку
    // вкладок, «Помощь» убрана. Меню «Инструменты» показывается, только
    // если в cfg/launcher.xml есть доступный инструмент — тогда строка
    // меню появляется снова (см. createToolsMenu).
    ui->menuBar->setVisible(false);

    connect(ui->cbScenario, &QComboBox::currentIndexChanged, this, &MainWindow::slotOnScenarioSelection);

    // Фото состава: картинка вписывается в свободную область карточки
    // с сохранением пропорций, исходный файл не меняется
    updateTrainPhoto();

    // Фон страниц вкладок: иначе под карточками просвечивает фон
    // QTabWidget (полоса другого оттенка). Остались «Одиночная игра»,
    // «Профиль» (между играми и настройками) и «Настройки».
    for (QWidget *page : { ui->tab_local_server, ui->tab_profile })
    {
        page->setAutoFillBackground(true);
        QPalette pal = page->palette();
        pal.setColor(QPalette::Window, QColor("#0E1014"));
        page->setPalette(pal);
    }

    ui->tbScenarioDescription->setTextInteractionFlags(Qt::NoTextInteraction);
    ui->tbScenarioDescription->setFocusPolicy(Qt::NoFocus);

    // Описания только для чтения: текст нельзя изменить (стереть или
    // дописать), выделение и прокрутка остаются доступны
    ui->ptRouteDescription->setReadOnly(true);
    ui->ptTrainDescription->setReadOnly(true);
    ui->tbScenarioDescription->setReadOnly(true);

    const QString columnStyle = QStringLiteral(
        "QGroupBox{background:qlineargradient(x1:0,y1:0,x2:0,y2:1,"
        "stop:0 #171B23,stop:1 #12151B);border:1px solid #282F3D;"
        "border-radius:12px;margin-top:0px;font-size:16px;font-weight:600;}");
    const QList<QPair<QGroupBox *, QString>> columns = {
        {ui->gbRoute, tr("Маршрут")},
        {ui->gbTrain, tr("Поезд")},
        {ui->gbScenario, tr("Сценарий")}
    };
    for (const auto &entry : columns)
    {
        QGroupBox *column = entry.first;
        column->setTitle(QString());
        column->setStyleSheet(columnStyle);
        auto *columnLayout = qobject_cast<QVBoxLayout *>(column->layout());
        if (columnLayout != nullptr)
        {
            auto *heading = new QLabel(entry.second, column);
            heading->setStyleSheet(QStringLiteral(
                "QLabel{color:#FFFFFF;font-size:15px;font-weight:600;"
                "margin:0px;padding:0px;background:transparent;border:none;}") );
            heading->setMinimumHeight(28);
            heading->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
            columnLayout->insertWidget(0, heading);
            columnLayout->setContentsMargins(18, 16, 18, 16);
            columnLayout->setSpacing(10);
        }
    }

    const QString descriptionStyle = QStringLiteral(
        "QPlainTextEdit,QTextBrowser{background-color:#191D26;"
        "border:1px solid #2D3545;border-radius:10px;color:#E5EAF2;"
        "font-size:14px;padding:8px;selection-background-color:#394458;}");
    ui->ptRouteDescription->setStyleSheet(descriptionStyle);
    ui->ptTrainDescription->setStyleSheet(descriptionStyle);
    ui->tbScenarioDescription->setStyleSheet(descriptionStyle);

    for (QLabel *caption : {ui->label_4, ui->label_5, ui->label_10})
    {
        caption->setContentsMargins(0, 0, 0, 8);
        caption->setMinimumHeight(26);
        caption->setMaximumHeight(QWIDGETSIZE_MAX);
        caption->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
    }
    ui->lwRoutes->setFixedHeight(150);
    ui->lwTrains->setFixedHeight(150);
    ui->cbScenario->setFixedHeight(44);

    const QString choiceStyle = QStringLiteral(
        "QListWidget{background:#191D26;border:1px solid #2D3545;border-radius:10px;"
        "color:#E5EAF2;font-size:14px;padding:0px;}"
        "QListWidget::item{height:44px;padding:0 10px;border-radius:8px;}"
        "QListWidget::item:selected{background:qlineargradient(x1:0,y1:0,x2:1,y2:0,"
        "stop:0 #E21A1A,stop:1 #B81414);color:#FFFFFF;font-size:14px;font-weight:bold;}"
        "QListWidget::item:hover:!selected{background:#252B36;}");
    ui->lwRoutes->setStyleSheet(choiceStyle);
    ui->lwTrains->setStyleSheet(choiceStyle);
    ui->cbScenario->setStyleSheet(QStringLiteral(
        "QComboBox{background:#1C212B;border:1px solid #323A4B;"
        "border-left:3px solid #E21A1A;border-radius:7px;color:#FFFFFF;"
        "font-size:14px;font-weight:bold;padding:0 10px;}"
        "QComboBox QAbstractItemView{background:#1C212B;color:#E5EAF2;"
        "selection-background-color:#B81414;border:1px solid #323A4B;}"));
    ui->lblTrainPhoto->setStyleSheet(QStringLiteral(
        "QLabel{background:qradialgradient(cx:0.5,cy:0.52,radius:0.72,fx:0.5,fy:0.52,"
        "stop:0 #232A38,stop:0.65 #161A22,stop:1 #11141A);"
        "border:1px solid #2E3646;border-radius:10px;}"));

        // Предстартовая диагностика GPU — временно отключена для отладки
    gpuDiagnostics();

    // Журнал диагностики показываем только при наличии сообщений
    ui->tbLogGPU->setVisible(!ui->tbLogGPU->toPlainText().trimmed().isEmpty());

    // Настройки графики — третья вкладка, её виджеты создаются здесь
    // Вкладка «Настройки» загружается сразу после создания виджетов, чтобы
    // значения были готовы до первого перехода пользователя на вкладку.
    setGraphicsWidgets();
    loadGraphicsSettings(QStringLiteral("settings"));

    // Профиль курсанта: первичная загрузка + живое обновление, когда
    // ИИ-инструктор переписывает profile_history.json после закрытия рейса
    ui->lblProfileRank->setText(tr("Иван Петров"));
    setupProfileTab();
    paintProfileKpi(0, 0);
    paintProfileCareer(0);
    refreshProfile();

    // Баннер сайта: картинка site_banner.png рядом с launcher.exe
    // (deploy\bin или deploy). Нет файла - рисуется тёмная заглушка.
    loadProfileSiteBanner();
    createToolsMenu();

    // Автообновление с GitHub.
    // update_config.json читается при запуске; если файла нет - он создаётся
    // с настройками по умолчанию (owner/magistral-rrs, main, 1.0.0)
    {
        QJsonObject update_cfg;
        loadUpdateConfig(update_cfg);
    }
    setupUpdateButton();
    setupNavigation();
    setupHome();
    setupStartupAuth();

    // Первый запуск после распаковки: однократно и ненавязчиво предложить
    // создать ярлык на рабочем столе. Флаг DesktopShortcutOffered=1
    // сохраняется в deploy\cfg\launcher.xml, чтобы не спрашивать повторно.
    if (!desktopShortcutOffered())
    {
        QTimer::singleShot(800, this, [this]()
        {
            const QString lnk = magistralDesktopShortcutPath();
            if (!lnk.isEmpty() && QFileInfo::exists(lnk))
            {
                markDesktopShortcutOffered();
                return;
            }
            QMessageBox box(this);
            box.setWindowTitle(QString::fromUtf8("МАГИСТРАЛЬ"));
            box.setIcon(QMessageBox::Question);
            box.setText(QString::fromUtf8(
                "Создать ярлык «МАГИСТРАЛЬ — Тренажёр ТУ10М-001» на рабочем столе?"));
            box.setInformativeText(QString::fromUtf8(
                "Ярлык позволит запускать тренажёр в один клик с рабочего стола."));
            QPushButton *yes = box.addButton(QString::fromUtf8("Создать ярлык"),
                                             QMessageBox::AcceptRole);
            box.addButton(QString::fromUtf8("Не сейчас"), QMessageBox::RejectRole);
            box.setDefaultButton(yes);
            box.exec();
            markDesktopShortcutOffered();
            if (box.clickedButton() == yes)
            {
                QString err;
                if (!createDesktopShortcut(&err) && !err.isEmpty())
                    QMessageBox::warning(this, QString::fromUtf8("МАГИСТРАЛЬ"), err);
            }
        });
    }
}

//------------------------------------------------------------------------------
// Настройки графики: вкладка «Настройки»
//------------------------------------------------------------------------------
void MainWindow::setGraphicsWidgets()
{
    settingsWindow = new GraphSettingsWindow(ui->tab_settings);
    Ui::SettingsWidgets *settings_ui = settingsWindow->getUi();
    graphicsSettingsLoading = true;
    QSignalBlocker blockApply(settings_ui->pbGraphApply);

    // Единственная страница «Настройки»: GraphSettingsWindow встраивается
    // прямо в layout вкладки, иначе он остаётся отдельным виджетом и
    // накладывается на страницу как невидимая «сирота»
    ui->settingsPageLayout->addWidget(settingsWindow);

    settings_ui->pbGraphApply->hide();
    settings_ui->pbGraphCancel->hide();

    connect(settings_ui->cbWindowDecoration, &QCheckBox::stateChanged, this, [this, settings_ui](int){
        settings_ui->pbGraphApply->setEnabled(true);
        saveGraphicsSettingsFromUi();
    });

    connect(settings_ui->cbStartRouteMap, &QCheckBox::stateChanged, this, [this, settings_ui](int){
        settings_ui->pbGraphApply->setEnabled(true);
        saveGraphicsSettingsFromUi();
    });

    connect(settings_ui->cbFullScreenMode, &QCheckBox::toggled, this, [this, settings_ui](bool full){
        QSignalBlocker block(settings_ui->cbWindowDecoration);
        settings_ui->cbWindowDecoration->setChecked(!full && findSetting(WIN_DECOR, fd_list).second.toBool());
        settings_ui->cbWindowDecoration->setEnabled(!full);
        settings_ui->pbGraphApply->setEnabled(true);
        saveGraphicsSettingsFromUi();
    });

    connect(settings_ui->sbWindowWidth, &QSpinBox::valueChanged, this, [this, settings_ui](int){
        settings_ui->pbGraphApply->setEnabled(true);
        saveGraphicsSettingsFromUi();
    });

    connect(settings_ui->sbWindowHeight, &QSpinBox::valueChanged, this, [this, settings_ui](int){
        settings_ui->pbGraphApply->setEnabled(true);
        saveGraphicsSettingsFromUi();
    });

    connect(settings_ui->cbLimitFPS, &QCheckBox::checkStateChanged, this, [this, settings_ui](Qt::CheckState state){

        settings_ui->pbGraphApply->setEnabled(true);
        settings_ui->sbMaxFPS->setEnabled(state == Qt::Checked);
        saveGraphicsSettingsFromUi();
    });

    connect(settings_ui->sbMaxFPS, &QSpinBox::valueChanged, this, [this, settings_ui](int){
        settings_ui->pbGraphApply->setEnabled(true);
        saveGraphicsSettingsFromUi();
    });

    connect(settings_ui->sbViewDistance, &QSpinBox::valueChanged, this, [this, settings_ui](int){
        settings_ui->pbGraphApply->setEnabled(true);
        saveGraphicsSettingsFromUi();
    });

    connect(settings_ui->sbDisplayNumber, &QSpinBox::valueChanged, this, [this, settings_ui](int){
        settings_ui->pbGraphApply->setEnabled(true);
        saveGraphicsSettingsFromUi();
    });

    // Смена видеокарты: текущий индекс GPU + доступный ей уровень MSAA
    connect(settings_ui->cbListGPU, &QComboBox::currentIndexChanged, this, [this, settings_ui](int idx){
        if (idx < 0 || idx >= static_cast<int>(gpus_info.size()))
        {
            return;
        }

        current_gpu_idx = idx;

        const int s = qRound(std::log2(gpus_info[idx].framebufferColorSamplesCounts));
        settings_ui->hsMSAA->setMaximum(qMax(0, s));
        settings_ui->hsMSAA->setValue(qMin(settings_ui->hsMSAA->value(), settings_ui->hsMSAA->maximum()));

        settings_ui->pbGraphApply->setEnabled(true);
        saveGraphicsSettingsFromUi();
    });

    connect(settings_ui->hsMSAA, &QSlider::valueChanged, this, [this, settings_ui](int){
        settings_ui->pbGraphApply->setEnabled(true);
        settings_ui->lMSAA->setText(QString("%1x").arg((1 << settings_ui->hsMSAA->value())));
        saveGraphicsSettingsFromUi();
    });



    // Списки заполняются до подключения обработчиков, чтобы не сработали
    // лишние сигналы при построении интерфейса
    settings_ui->cbSwadowsQuality->addItem(tr("Низкое"));
    settings_ui->cbSwadowsQuality->addItem(tr("Среднее"));
    settings_ui->cbSwadowsQuality->addItem(tr("Высокое"));
    settings_ui->cbSwadowsQuality->addItem(tr("Очень высокое"));
    settings_ui->cbSwadowsQuality->addItem(tr("Настраиваемое"));

    for (uint32_t resolution : shadowMapResolution)
    {
        settings_ui->cbShadowsMap->addItem(QString::number(resolution));
    }

    settings_ui->cbSwadowsQuality->setCurrentIndex(1);
    settings_ui->cbShadowsMap->setCurrentIndex(1);

    // Пресеты качества теней: каждому соответствует карта теней,
    // число каскадов и дальность
    connect(settings_ui->cbSwadowsQuality, &QComboBox::currentIndexChanged, this, [this, settings_ui](int idx){

        if (idx >= 0 && idx < static_cast<int>(shadowsPresets.size()))
        {
            auto sp = shadowsPresets[idx];

            settings_ui->cbShadowsMap->setCurrentIndex(sp.resolution_idx);
            settings_ui->hsShadowsCascades->setValue(sp.cascades);
            settings_ui->hsShadowsDistance->setValue(sp.distanse);
            settings_ui->lShadowsCascades->setText(QString::number(sp.cascades));
            settings_ui->lShadowsDistance->setText(QString::number(sp.distanse));
        }

        settings_ui->pbGraphApply->setEnabled(true);
        saveGraphicsSettingsFromUi();
    });

    connect(settings_ui->cbShowShadows, &QCheckBox::stateChanged, this, [this, settings_ui](int){

        const bool on = settings_ui->cbShowShadows->checkState() == Qt::CheckState::Checked;

        settings_ui->cbSwadowsQuality->setEnabled(on);
        settings_ui->cbShadowsMap->setEnabled(on);
        settings_ui->hsShadowsCascades->setEnabled(on);
        settings_ui->hsShadowsDistance->setEnabled(on);

        settings_ui->pbGraphApply->setEnabled(true);
        saveGraphicsSettingsFromUi();
    });

    connect(settings_ui->hsShadowsCascades, &QSlider::valueChanged, this, [this, settings_ui](int idx){
        settings_ui->lShadowsCascades->setText(QString("%1").arg(idx));
        saveGraphicsSettingsFromUi();
    });

    connect(settings_ui->hsShadowsDistance, &QSlider::valueChanged, this, [this, settings_ui](int idx){
        settings_ui->lShadowsDistance->setText(QString("%1").arg(idx));
        saveGraphicsSettingsFromUi();
    });

    connect(settings_ui->cbShadowsMap, &QComboBox::currentIndexChanged, this, [this, settings_ui](int idx){

        if (idx > 0 && idx < shadowMapResolution.size())
        {
            auto resolution = shadowMapResolution[idx];

            int index = 0;
            findSetting(SHADOW_RESOLUTION, fd_list, index);
            fd_list[index] = QPair<QString, QVariant>(SHADOW_RESOLUTION, resolution);
        }
        saveGraphicsSettingsFromUi();
    });

    // настройки перечитываются каждый раз, когда открывают вкладку
    // стартовые значения, чтобы вкладка не была пустой до чтения настроек
    settings_ui->sbWindowWidth->setRange(320, 10000);
    settings_ui->sbWindowHeight->setRange(240, 10000);
    settings_ui->sbMaxFPS->setRange(1, 1000);
    settings_ui->sbDisplayNumber->setRange(0, 8);
    settings_ui->hsMSAA->setRange(0, 3);

    settings_ui->pbGraphApply->setEnabled(false);
    graphicsSettingsLoading = false;

    connect(ui->twMain, &QTabWidget::currentChanged, this, [this, settings_ui](int idx)
    {
        if (idx == ui->twMain->indexOf(ui->tab_settings))
        {
            showSettingsTab();
        }

        // «Профиль»: данные обновляются автоматически при каждом открытии
        // вкладки (кнопки «Обновить данные» больше нет)
        if (idx == ui->twMain->indexOf(ui->tab_profile))
        {
            refreshProfile();
            if (ui->pbProfileSiteBanner != nullptr)
            {
                ui->pbProfileSiteBanner->update();
            }
        }
    });
}


//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
MainWindow::~MainWindow()
{
    delete settingsWindow;
    delete ui;
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MainWindow::setSettingsGPU(const gpus_info_list_t &gpus_info)
{
    Ui::SettingsWidgets *settings_ui = settingsWindow->getUi();

    this->gpus_info = gpus_info;

    if (gpus_info.empty())
    {
        return;
    }


    // Выбираем самый производительный GPU из найденных в качестве текущего
    int max_score = 0;
    int best_gpu_idx = -1;

    for (size_t i = 0; i < gpus_info.size(); ++i)
    {
        auto &gpu_info = gpus_info[i];

        if (gpu_info.score > max_score)
        {
            max_score = gpu_info.score;
            best_gpu_idx = i;
        }
    }

    // Список видеокарт в «Настройках»
    {
        QSignalBlocker blocker(settings_ui->cbListGPU);
        settings_ui->cbListGPU->clear();

        for (const auto &gpu_info : gpus_info)
        {
            settings_ui->cbListGPU->addItem(gpu_info.deviceName);
        }
    }

    // Если видюха еще не настраивалась никогда
    if (current_gpu_idx == -1)
    {
        // выбираем лючшую из найденных
        current_gpu_idx = best_gpu_idx;

        setDefaultSettingsForChangedGPU(current_gpu_idx);

        // Сохраняем настройки
        saveGraphSettings(fd_list);
    }
    else
    {
        // Пытаемся найти GPU по аппаратному ID из конфига
        int saved_vendor_id = 0;
        int saved_device_id = 0;

        for (const auto& field : fd_list)
        {
            if (field.first == PHYSICAL_DEVICE_VENDOR_ID)
                saved_vendor_id = field.second.toInt();
            if (field.first == PHYSICAL_DEVICE_DEVICE_ID)
                saved_device_id = field.second.toInt();
        }

        int matched_idx = -1;
        if (saved_vendor_id != 0 && saved_device_id != 0)
        {
            for (size_t i = 0; i < gpus_info.size(); ++i)
            {
                if (gpus_info[i].vendorID == static_cast<uint32_t>(saved_vendor_id) &&
                    gpus_info[i].deviceID == static_cast<uint32_t>(saved_device_id))
                {
                    matched_idx = static_cast<int>(i);
                    break;
                }
            }
        }

        if (matched_idx >= 0)
        {
            current_gpu_idx = matched_idx;
        }
        else if (current_gpu_idx >= 0 && current_gpu_idx < static_cast<int>(gpus_info.size()))
        {
            // Fallback на старый индекс, если не нашли по ID
        }
        else
        {
            current_gpu_idx = best_gpu_idx;
        }

        auto &gpu_info = gpus_info[current_gpu_idx];

        // Отмечаем выбранную видеокарту в списке
        if (current_gpu_idx >= 0 && current_gpu_idx < settings_ui->cbListGPU->count())
        {
            QSignalBlocker blocker(settings_ui->cbListGPU);
            settings_ui->cbListGPU->setCurrentIndex(current_gpu_idx);
        }

        // Устанавливаем максимальный уровень сглаживания MSAA который обеспечивает GPU
        int s = qRound(std::log2(gpu_info.framebufferColorSamplesCounts));
        settings_ui->hsMSAA->setMaximum(qMax(0, s));
        settings_ui->hsMSAA->setValue(qMin(settings_ui->hsMSAA->value(), settings_ui->hsMSAA->maximum()));

        // Фиксируем в XML выбранный адаптер, если его ID ещё не были записаны.
        if (saved_vendor_id == 0 || saved_device_id == 0)
        {
            saveGraphicsSettingsFromUi();
        }
    }
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MainWindow::loadGraphicsSettings(QString file_name)
{
    if (settingsWindow == nullptr)
    {
        return;
    }
    Ui::SettingsWidgets *settings_ui = settingsWindow->getUi();

    FileSystem &fs = FileSystem::getInstance();
    QString config_dir = QString(fs.getConfigDir().c_str());

    settings_path = config_dir + fs.separator() + file_name + ".xml";
    // Отдельный член: settings_path перезаписывается loadConfig() путём к
    // launcher.xml, из-за чего настройки графики сохранялись не туда.
    graphics_settings_path = settings_path;

    QString secName = "Viewer";

    CfgReader   cfg;

    const bool loaded = cfg.load(settings_path);
    fd_list.clear();
    current_gpu_idx = -1;
    start_route_map_enabled = false;

    if (loaded)
    {
        int width = 0;
        cfg.getInt(secName, WIDTH, width);
        fd_list.append(QPair<QString, QVariant>(WIDTH, width));

        int height = 0;
        cfg.getInt(secName, HEIGHT, height);
        fd_list.append(QPair<QString, QVariant>(HEIGHT, height));

        bool fullscreen = true;
        if (cfg.getBool(secName, FULLSCREEN, fullscreen) && !fullscreen)
        {
            // Старые поставки содержали явный ноль. Меняем только нетронутые
            // шаблоны, сохраняя оконный режим в пользовательских конфигурациях.
            QFile original(settings_path);
            if (original.open(QIODevice::ReadOnly | QIODevice::Text)) {
                const auto digest = QCryptographicHash::hash(original.readAll(), QCryptographicHash::Sha256).toHex();
                fullscreen = digest == "f8c4d3b238cf3123284e4b2aca44ac353f2c6a0560fb8f9726f50143f7246cb2"
                          || digest == "ad4feddf822bf8ff9e0201547c8a56977dfac89d04e95ab597ace51c725aabb6";
            }
        }
        fd_list.append(QPair<QString, QVariant>(FULLSCREEN, int(fullscreen)));

        double fovY = 0;
        cfg.getDouble(secName, FOV_Y, fovY);
        fd_list.append(QPair<QString, QVariant>(FOV_Y, fovY));

        double zNear = 0;
        cfg.getDouble(secName, ZNEAR, zNear);
        fd_list.append(QPair<QString, QVariant>(ZNEAR, zNear));

        double zFar = 0;
        cfg.getDouble(secName, ZFAR, zFar);
        fd_list.append(QPair<QString, QVariant>(ZFAR, zFar));

        int screen_num = 0;
        cfg.getInt(secName, SCREEN_NUM, screen_num);
        fd_list.append(QPair<QString, QVariant>(SCREEN_NUM, screen_num));

        bool decoration = true;
        cfg.getBool(secName, fullscreen ? QStringLiteral("WindowedDecoration") : WIN_DECOR, decoration);
        const int win_decor = int(decoration);
        fd_list.append(QPair<QString, QVariant>(WIN_DECOR, win_decor));

        int double_buff = 1;
        cfg.getInt(secName, DOUBLE_BUFF, double_buff);
        fd_list.append(QPair<QString, QVariant>(DOUBLE_BUFF, double_buff));

        int vsync = 0;
        cfg.getInt(secName, VSYNC, vsync);
        fd_list.append(QPair<QString, QVariant>(VSYNC, vsync));

        int max_fps = 60;
        cfg.getInt(secName, MAX_FPS, max_fps);
        fd_list.append(QPair<QString, QVariant>(MAX_FPS, max_fps));

        cfg.getInt(secName, PHYSICAL_DEVICE, current_gpu_idx);
        fd_list.append(QPair<QString, QVariant>(PHYSICAL_DEVICE, current_gpu_idx));

        {
            int tmp = 0;
            cfg.getInt(secName, PHYSICAL_DEVICE_VENDOR_ID, tmp);
            fd_list.append(QPair<QString, QVariant>(PHYSICAL_DEVICE_VENDOR_ID, tmp));
        }
        {
            int tmp = 0;
            cfg.getInt(secName, PHYSICAL_DEVICE_DEVICE_ID, tmp);
            fd_list.append(QPair<QString, QVariant>(PHYSICAL_DEVICE_DEVICE_ID, tmp));
        }

        double view_dist = 2000;
        cfg.getDouble(secName, VIEW_DIST, view_dist);
        fd_list.append(QPair<QString, QVariant>(VIEW_DIST, view_dist));

        int samples = 4;
        cfg.getInt(secName, SAMPLES, samples);
        fd_list.append(QPair<QString, QVariant>(SAMPLES, samples));

        int depthFormat = 0;
        cfg.getInt(secName, DEPTH_FORMAT, depthFormat);
        fd_list.append(QPair<QString, QVariant>(DEPTH_FORMAT, depthFormat));

        bool shadow = true;
        cfg.getBool(secName, SHADOW, shadow);
        fd_list.append(QPair<QString, QVariant>(SHADOW, shadow));

        int shadows_preset = 1;
        cfg.getInt(secName, SHADOWS_PRESET, shadows_preset);
        fd_list.append(QPair<QString, QVariant>(SHADOWS_PRESET, shadows_preset));

        double shadow_dist = 300;
        cfg.getDouble(secName, SHADOW_DISTANCE, shadow_dist);
        fd_list.append(QPair<QString, QVariant>(SHADOW_DISTANCE, qRound(shadow_dist)));

        int shadows_cascade = 3;
        cfg.getInt(secName, SHADOW_CASCADE, shadows_cascade);
        fd_list.append(QPair<QString, QVariant>(SHADOW_CASCADE, shadows_cascade));

        int shadows_resolution = 2048;
        cfg.getInt(secName, SHADOW_RESOLUTION, shadows_resolution);
        fd_list.append(QPair<QString, QVariant>(SHADOW_RESOLUTION, shadows_resolution));

        // По умолчанию false: при старте открывается только 3D-окно кабины.
        // Прочитанное с диска значение запоминаем в переменной класса, чтобы
        // переключение вкладок и запуск рейса не теряли выбор пользователя.
        bool start_with_route_map = false;
        cfg.getBool(secName, START_WITH_ROUTE_MAP, start_with_route_map);
        start_route_map_enabled = start_with_route_map;
        fd_list.append(QPair<QString, QVariant>(START_WITH_ROUTE_MAP, start_with_route_map));
    }

    // При загрузке виджеты не должны запускать сохранение и перезаписывать
    // XML значениями, которые ещё не прошли проверку.
    graphicsSettingsLoading = true;
    normalizeGraphicsSettings();
    updateGraphSettings(fd_list, settings_ui);
    graphicsSettingsLoading = false;
    settings_ui->pbGraphApply->setEnabled(false);

    // Если у конфигурации нет ключей аппаратного ID видеокарты, сохранение
    // произойдёт после обнаружения реальных Vulkan-адаптеров в setSettingsGPU().
    if (gpus_info.empty() || (findSetting(PHYSICAL_DEVICE_VENDOR_ID, fd_list).second.toInt() != 0 &&
                              findSetting(PHYSICAL_DEVICE_DEVICE_ID, fd_list).second.toInt() != 0))
    {
        saveGraphSettings(fd_list);
    }
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MainWindow::normalizeGraphicsSettings()
{
    if (settingsWindow == nullptr)
    {
        return;
    }
    Ui::SettingsWidgets *settings_ui = settingsWindow->getUi();

    const QRect screen_rect = (QGuiApplication::primaryScreen() != nullptr)
        ? QGuiApplication::primaryScreen()->geometry()
        : QRect(0, 0, 1920, 1080);
    const int default_width = qBound(640, screen_rect.width(), 10000);
    const int default_height = qBound(480, screen_rect.height(), 10000);

    auto ensure = [this](const QString &key, const QVariant &value) {
        int idx = -1;
        findSetting(key, fd_list, idx);
        if (idx >= 0)
            fd_list[idx] = QPair<QString, QVariant>(key, value);
        else
            fd_list.append(QPair<QString, QVariant>(key, value));
    };
    auto value = [this](const QString &key) {
        return findSetting(key, fd_list).second;
    };

    int width = value(WIDTH).toInt();
    int height = value(HEIGHT).toInt();
    if (width < 640 || width > 10000)
        width = default_width;
    if (height < 480 || height > 10000)
        height = default_height;
    ensure(WIDTH, width);
    ensure(HEIGHT, height);

    ensure(WIN_DECOR, value(WIN_DECOR).isValid() ? (value(WIN_DECOR).toInt() != 0 ? 1 : 0) : 1);
    ensure(FULLSCREEN, !value(FULLSCREEN).isValid() || value(FULLSCREEN).toBool() ? 1 : 0);
    ensure(SCREEN_NUM, qBound(0, value(SCREEN_NUM).toInt(), 8));
    ensure(START_WITH_ROUTE_MAP, value(START_WITH_ROUTE_MAP).toBool());
    ensure(DOUBLE_BUFF, value(DOUBLE_BUFF).isValid() ? (value(DOUBLE_BUFF).toInt() != 0 ? 1 : 0) : 1);

    int max_fps = value(MAX_FPS).toInt();
    if (max_fps < 15 || max_fps > 1000)
        max_fps = 60;
    ensure(MAX_FPS, max_fps);
    // Галочка «Ограничить частоту кадров» должна быть включена по умолчанию;
    // VSync при этом не мешает ограничению FPS.
    if (!value(VSYNC).isValid())
        ensure(VSYNC, 0);
    else
        ensure(VSYNC, value(VSYNC).toInt() != 0 ? 1 : 0);

    int view_distance = qRound(value(VIEW_DIST).toDouble());
    if (view_distance < 100 || view_distance > 20000)
        view_distance = 2000;
    ensure(VIEW_DIST, view_distance);

    double fov = value(FOV_Y).toDouble();
    if (fov <= 1.0 || fov >= 180.0)
        fov = 55.0;
    ensure(FOV_Y, fov);
    double z_near = value(ZNEAR).toDouble();
    if (z_near <= 0.0)
        z_near = 0.1;
    ensure(ZNEAR, z_near);
    double z_far = value(ZFAR).toDouble();
    if (z_far <= 0.0)
        z_far = 5000.0;
    ensure(ZFAR, z_far);

    int samples = value(SAMPLES).toInt();
    if (samples <= 0 || (samples & (samples - 1)) != 0)
        samples = 4;
    int msaa_level = qBound(0, qRound(std::log2(samples)), 4);
    samples = 1 << msaa_level;
    ensure(SAMPLES, samples);
    settings_ui->hsMSAA->setRange(0, 4);
    settings_ui->hsMSAA->setValue(msaa_level);

    const bool has_shadow_key = value(SHADOW).isValid();
    ensure(SHADOW, has_shadow_key ? value(SHADOW).toBool() : true);

    int preset = value(SHADOWS_PRESET).toInt();
    if (preset < 0 || preset >= static_cast<int>(shadowsPresets.size()))
        preset = 1;
    ensure(SHADOWS_PRESET, preset);

    int shadow_resolution = value(SHADOW_RESOLUTION).toInt();
    if (shadow_resolution != 1024 && shadow_resolution != 2048 && shadow_resolution != 4096)
        shadow_resolution = 2048;
    ensure(SHADOW_RESOLUTION, shadow_resolution);

    int cascades = value(SHADOW_CASCADE).toInt();
    if (cascades < 1 || cascades > 4)
        cascades = 3;
    ensure(SHADOW_CASCADE, cascades);

    int shadow_distance = qRound(value(SHADOW_DISTANCE).toDouble());
    if (shadow_distance < 30 || shadow_distance > 500)
        shadow_distance = 300;
    ensure(SHADOW_DISTANCE, shadow_distance);

    current_gpu_idx = qBound(0, current_gpu_idx, qMax(0, static_cast<int>(gpus_info.size()) - 1));
    ensure(PHYSICAL_DEVICE, current_gpu_idx);
    if (!gpus_info.empty())
    {
        const auto &gpu = gpus_info[current_gpu_idx];
        ensure(PHYSICAL_DEVICE_VENDOR_ID, static_cast<uint32_t>(gpu.vendorID));
        ensure(PHYSICAL_DEVICE_DEVICE_ID, static_cast<uint32_t>(gpu.deviceID));
    }
    start_route_map_enabled = value(START_WITH_ROUTE_MAP).toBool();
}

//------------------------------------------------------------------------------
// Сохранить текущие значения виджетов вкладки «Настройки» в settings.xml.
// Во время загрузки виджетов запись подавлена, чтобы не затереть файл.
//------------------------------------------------------------------------------
bool MainWindow::saveGraphicsSettingsFromUi()
{
    if (graphicsSettingsLoading || settingsWindow == nullptr)
        return false;

    Ui::SettingsWidgets *settings_ui = settingsWindow->getUi();
    applyGraphSettings(fd_list, settings_ui);
    const bool saved = saveGraphSettings(fd_list);
    settings_ui->pbGraphApply->setEnabled(!saved);
    return saved;
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MainWindow::ulockShadowsSettings(Ui::SettingsWidgets *settings_ui, bool lock)
{
    // Сам список качества не блокируется никогда: он должен оставаться
    // рабочим, даже если настройки теней загрузились с ошибкой
    settings_ui->cbSwadowsQuality->setEnabled(true);

    settings_ui->cbShadowsMap->setEnabled(lock);
    settings_ui->hsShadowsCascades->setEnabled(lock);
    settings_ui->hsShadowsDistance->setEnabled(lock);
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MainWindow::updateGraphSettings(FieldsDataList &fd_list, Ui::SettingsWidgets *settings_ui)
{
    const bool previous_loading = graphicsSettingsLoading;
    graphicsSettingsLoading = true;
    QSignalBlocker blockApply(settings_ui->pbGraphApply);
    QSignalBlocker blockWidth(settings_ui->sbWindowWidth);
    QSignalBlocker blockHeight(settings_ui->sbWindowHeight);
    QSignalBlocker blockFullscreen(settings_ui->cbFullScreenMode);
    QSignalBlocker blockDecor(settings_ui->cbWindowDecoration);
    QSignalBlocker blockMap(settings_ui->cbStartRouteMap);
    QSignalBlocker blockLimit(settings_ui->cbLimitFPS);
    QSignalBlocker blockFps(settings_ui->sbMaxFPS);
    QSignalBlocker blockDisplay(settings_ui->sbDisplayNumber);
    QSignalBlocker blockView(settings_ui->sbViewDistance);
    QSignalBlocker blockMsaa(settings_ui->hsMSAA);
    QSignalBlocker blockShadow(settings_ui->cbShowShadows);
    QSignalBlocker blockQuality(settings_ui->cbSwadowsQuality);
    QSignalBlocker blockCascade(settings_ui->hsShadowsCascades);
    QSignalBlocker blockDistance(settings_ui->hsShadowsDistance);
    QSignalBlocker blockMapRes(settings_ui->cbShadowsMap);
    QSignalBlocker blockGpu(settings_ui->cbListGPU);

    settings_ui->sbWindowWidth->setValue(findSetting(WIDTH, fd_list).second.toInt());
    settings_ui->sbWindowHeight->setValue(findSetting(HEIGHT, fd_list).second.toInt());

    const bool full = findSetting(FULLSCREEN, fd_list).second.toBool();
    settings_ui->cbFullScreenMode->setChecked(full);
    settings_ui->cbWindowDecoration->setEnabled(!full);
    settings_ui->cbWindowDecoration->setChecked(!full && findSetting(WIN_DECOR, fd_list).second.toBool());

    // Ключ может отсутствовать в fd_list (например, loadGraphicsSettings()
    // не смог прочитать файл). В этом случае findSetting() возвращает
    // невалидный QVariant, а его toBool() == false - галочка сбрасывалась
    // при каждом возврате на вкладку. Берём сохранённое состояние класса.
    {
        int start_map_idx = -1;
        QPair<QString, QVariant> start_map =
            findSetting(START_WITH_ROUTE_MAP, fd_list, start_map_idx);
        const bool start_map_on = (start_map_idx >= 0)
            ? start_map.second.toBool()
            : start_route_map_enabled;

        settings_ui->cbStartRouteMap->setCheckState(
            start_map_on ? Qt::CheckState::Checked : Qt::CheckState::Unchecked);
    }

    findSetting(VSYNC, fd_list).second == 1 ?
        settings_ui->cbLimitFPS->setCheckState(Qt::CheckState::Unchecked) :
        settings_ui->cbLimitFPS->setCheckState(Qt::CheckState::Checked);

    settings_ui->sbMaxFPS->setValue(findSetting(MAX_FPS, fd_list).second.toInt());

    

    settings_ui->sbDisplayNumber->setValue(findSetting(SCREEN_NUM, fd_list).second.toInt());

    settings_ui->sbViewDistance->setValue(findSetting(VIEW_DIST, fd_list).second.toInt());

    int samples = findSetting(SAMPLES, fd_list).second.toInt();
    int s = qRound(std::log2(samples));
    settings_ui->hsMSAA->setValue(s);    

    bool shadow = findSetting(SHADOW, fd_list).second.toBool();
    shadow ? settings_ui->cbShowShadows->setCheckState(Qt::CheckState::Checked) : settings_ui->cbShowShadows->setCheckState(Qt::CheckState::Unchecked);
    settings_ui->cbSwadowsQuality->setEnabled(true);

    int shadows_preset = findSetting(SHADOWS_PRESET, fd_list).second.toInt();

    if (shadows_preset >= 0 && shadows_preset < settings_ui->cbSwadowsQuality->count())
    {
        settings_ui->cbSwadowsQuality->setCurrentIndex(shadows_preset);
    }
    else if (settings_ui->cbSwadowsQuality->count() > 0)
    {
        settings_ui->cbSwadowsQuality->setCurrentIndex(0);
    }

    if (shadows_preset >= shadowsPresets.size())
    {
        ulockShadowsSettings(settings_ui, true);
    }
    else
    {
        ulockShadowsSettings(settings_ui, false);
    }

    for (size_t i = 0; i < shadowMapResolution.size() &&
                        i < static_cast<size_t>(settings_ui->cbShadowsMap->count()); ++i)
    {
        if (shadowMapResolution[i] == findSetting(SHADOW_RESOLUTION, fd_list).second.toInt())
        {
            settings_ui->cbShadowsMap->setCurrentIndex(static_cast<int>(i));
        }
    }

    settings_ui->hsShadowsCascades->setValue(findSetting(SHADOW_CASCADE, fd_list).second.toInt());
    settings_ui->lShadowsCascades->setText(QString("%1").arg(settings_ui->hsShadowsCascades->value()));

    settings_ui->hsShadowsDistance->setValue(findSetting(SHADOW_DISTANCE, fd_list).second.toInt());
    settings_ui->lShadowsDistance->setText(QString("%1").arg(settings_ui->hsShadowsDistance->value()));

    settings_ui->pbGraphApply->setEnabled(false);
    graphicsSettingsLoading = previous_loading;
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MainWindow::applyGraphSettings(FieldsDataList &fd_list,
                                             Ui::SettingsWidgets *settings_ui)
{
    int idx = 0;

    findSetting(WIDTH, fd_list, idx);
    fd_list[idx] = QPair<QString, QVariant>(WIDTH, settings_ui->sbWindowWidth->value());

    findSetting(HEIGHT, fd_list, idx);
    fd_list[idx] = QPair<QString, QVariant>(HEIGHT, settings_ui->sbWindowHeight->value());

    findSetting(FULLSCREEN, fd_list, idx);
    if (settings_ui->cbFullScreenMode->checkState() == Qt::CheckState::Checked)
    {
        fd_list[idx] = QPair<QString, QVariant>(FULLSCREEN, 1);
    }
    else
    {
        fd_list[idx] = QPair<QString, QVariant>(FULLSCREEN, 0);
    }

    findSetting(VSYNC, fd_list, idx);
    if (settings_ui->cbLimitFPS->checkState() == Qt::CheckState::Checked)
    {
        fd_list[idx] = QPair<QString, QVariant>(VSYNC, 0);
    }
    else
    {
        fd_list[idx] = QPair<QString, QVariant>(VSYNC, 1);
    }

    findSetting(MAX_FPS, fd_list, idx);
    fd_list[idx] = QPair<QString, QVariant>(MAX_FPS, settings_ui->sbMaxFPS->value());

    findSetting(PHYSICAL_DEVICE, fd_list, idx);
    fd_list[idx] = QPair<QString, QVariant>(PHYSICAL_DEVICE, current_gpu_idx);

    int gpu_idx = current_gpu_idx;
    if (gpu_idx >= 0 && gpu_idx < static_cast<int>(gpus_info.size()))
    {
        findSetting(PHYSICAL_DEVICE_VENDOR_ID, fd_list, idx);
        fd_list[idx] = QPair<QString, QVariant>(PHYSICAL_DEVICE_VENDOR_ID, static_cast<uint32_t>(gpus_info[gpu_idx].vendorID));

        findSetting(PHYSICAL_DEVICE_DEVICE_ID, fd_list, idx);
        fd_list[idx] = QPair<QString, QVariant>(PHYSICAL_DEVICE_DEVICE_ID, static_cast<uint32_t>(gpus_info[gpu_idx].deviceID));
    }

    // Рамку оконного режима запоминаем независимо от полноэкранного.
    if (!settings_ui->cbFullScreenMode->isChecked()) {
        findSetting(WIN_DECOR, fd_list, idx);
        fd_list[idx].second = int(settings_ui->cbWindowDecoration->isChecked());
    }

    {
        // findSetting() не находит отсутствующий ключ и оставляет idx
        // прежним — запись в fd_list[idx] ушла бы не туда или за границу.
        bool start_with_route_map = settings_ui->cbStartRouteMap->checkState() == Qt::CheckState::Checked;
        // Запоминаем в переменной класса: сюда же смотрит запуск рейса и
        // повторное открытие вкладки «Настройки» (см. isStartRouteMapEnabled).
        start_route_map_enabled = start_with_route_map;
        int start_map_idx = -1;
        findSetting(START_WITH_ROUTE_MAP, fd_list, start_map_idx);

        if (start_map_idx >= 0)
        {
            fd_list[start_map_idx] = QPair<QString, QVariant>(START_WITH_ROUTE_MAP, start_with_route_map);
        }
        else
        {
            fd_list.append(QPair<QString, QVariant>(START_WITH_ROUTE_MAP, start_with_route_map));
        }
    }

    findSetting(SCREEN_NUM, fd_list, idx);
    fd_list[idx] = QPair<QString, QVariant>(SCREEN_NUM, settings_ui->sbDisplayNumber->value());

    findSetting(VIEW_DIST, fd_list, idx);
    fd_list[idx] = QPair<QString, QVariant>(VIEW_DIST, settings_ui->sbViewDistance->value());

    findSetting(SAMPLES, fd_list, idx);
    int samples = (1 << settings_ui->hsMSAA->value());
    fd_list[idx] = QPair<QString, QVariant>(SAMPLES, samples);

    findSetting(SHADOW, fd_list, idx);
    fd_list[idx] = QPair<QString, QVariant>(SHADOW, settings_ui->cbShowShadows->checkState() == Qt::CheckState::Checked ? true : false);

    findSetting(SHADOW_RESOLUTION, fd_list, idx);
    fd_list[idx] = QPair<QString, QVariant>(SHADOW_RESOLUTION, shadowMapResolution[settings_ui->cbShadowsMap->currentIndex()]);

    findSetting(SHADOW_CASCADE, fd_list, idx);
    fd_list[idx] = QPair<QString, QVariant>(SHADOW_CASCADE, settings_ui->hsShadowsCascades->value());

    findSetting(SHADOW_DISTANCE, fd_list, idx);
    fd_list[idx] = QPair<QString, QVariant>(SHADOW_DISTANCE, settings_ui->hsShadowsDistance->value());

    findSetting(SHADOWS_PRESET, fd_list, idx);
    fd_list[idx] = QPair<QString, QVariant>(SHADOWS_PRESET, settings_ui->cbSwadowsQuality->currentIndex());
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
bool MainWindow::saveGraphSettings(FieldsDataList &fields)
{
    // Viewer читает настройки при создании окна. Записываем их одной
    // операцией, в том числе если в старом XML отсутствуют нужные узлы.
    QDomDocument doc;
    QFile file(graphics_settings_path);
    if (file.exists()) {
        if (!file.open(QIODevice::ReadOnly) || !doc.setContent(&file)) return false;
        file.close();
    } else {
        doc.appendChild(doc.createElement("Config"));
    }
    auto root = doc.documentElement();
    if (root.tagName() != "Config") return false;
    auto viewer = root.firstChildElement("Viewer");
    if (viewer.isNull()) viewer = root.appendChild(doc.createElement("Viewer")).toElement();
    auto write = [&](const QString &name, const QString &value) {
        auto node = viewer.firstChildElement(name);
        if (node.isNull()) node = viewer.appendChild(doc.createElement(name)).toElement();
        if (node.firstChild().isNull()) node.appendChild(doc.createTextNode(value));
        else node.firstChild().setNodeValue(value);
    };
    const bool full = findSetting(FULLSCREEN, fields).second.toBool();
    for (const auto &field : fields) {
        if (field.first == WIN_DECOR) {
            write("WindowedDecoration", field.second.toString());
            write(WIN_DECOR, full ? QStringLiteral("0") : field.second.toString());
        } else if (field.first == FULLSCREEN || !viewer.firstChildElement(field.first).isNull()
                   || field.first == START_WITH_ROUTE_MAP) {
            write(field.first, field.second.toString());
        }
    }
    const auto xml = doc.toByteArray(4);
    QSaveFile out(graphics_settings_path);
    return out.open(QIODevice::WriteOnly) && out.write(xml) == xml.size() && out.commit();
}

//------------------------------------------------------------------------------
void MainWindow::showSettingsTab()
{
    Ui::SettingsWidgets *settings_ui = settingsWindow->getUi();

    // список видеокарт может быть ещё не заполнен (проверка Vulkan
    // не выполнялась) — тогда заполняем его здесь
    if (!gpus_info.empty())
    {
        setSettingsGPU(gpus_info);
    }

    // Поле «Качество теней» не должно оставаться пустым: если индекс
    // невалиден или пуст — ставим «Среднее». То же для карты теней.
    if (settings_ui->cbSwadowsQuality->currentIndex() < 0)
    {
        settings_ui->cbSwadowsQuality->setCurrentIndex(
            settings_ui->cbSwadowsQuality->count() > 1 ? 1 : 0);
    }

    if (settings_ui->cbShadowsMap->currentIndex() < 0)
    {
        settings_ui->cbShadowsMap->setCurrentIndex(
            settings_ui->cbShadowsMap->count() > 1 ? 1 : 0);
    }

    settings_ui->pbGraphApply->setEnabled(false);
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MainWindow::setDefaultSettingsForChangedGPU(int gpu_idx)
{
    Ui::SettingsWidgets *settings_ui = settingsWindow->getUi();

    auto &gpu_info = gpus_info[gpu_idx];    

    applyGraphSettings(fd_list, settings_ui);
    updateGraphSettings(fd_list, settings_ui);
}


//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MainWindow::slotApplyGraphSettings()
{
    Ui::SettingsWidgets *settings_ui = settingsWindow->getUi();

    applyGraphSettings(fd_list, settings_ui);

    updateGraphSettings(fd_list, settings_ui);

    settings_ui->pbGraphApply->setEnabled(false);

    saveGraphSettings(fd_list);
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MainWindow::slotCancelGraphSettings()
{
    updateGraphSettings(fd_list, settingsWindow->getUi());
    settingsWindow->getUi()->pbGraphApply->setEnabled(false);
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MainWindow::updateTrainPhoto()
{
    QLabel *photo = ui->lblTrainPhoto;
    const QPixmap source(":/images/images/magnistral_train.png");

    if (photo == nullptr || source.isNull())
    {
        return;
    }

    QWidget *card = photo->parentWidget();

    // Свободное место внутри карточки: вычитаем заголовок и поля
    QRect card_rect = card->contentsRect();

    // Фото вписывается целиком с сохранением пропорций: не больше ширины
    // карточки и не больше её высоты (исходник не меняется)
    QSize area(card_rect.width() - 24, card_rect.height() - 40);

    if (area.width() < 32 || area.height() < 32)
    {
        return;
    }

    // картинка масштабируется и центрируется в карточке (alignment в .ui)
    QPixmap scaled = source.scaled(area, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    photo->setPixmap(scaled);
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MainWindow::resizeEvent(QResizeEvent *event)
{
    QMainWindow::resizeEvent(event);
    updateTrainPhoto();

    // Размер правой колонки изменился: баннер сайта перерисовывается
    // по новому размеру с сохранением пропорций
    if (ui != nullptr && ui->pbProfileSiteBanner != nullptr)
    {
        ui->pbProfileSiteBanner->update();
    }
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MainWindow::showEvent(QShowEvent *event)
{
    QMainWindow::showEvent(event);
    updateTrainPhoto();

}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MainWindow::init()
{
    const FileSystem &fs = FileSystem::getInstance();

    loadRoutesList(fs.getRouteRootDir());
    loadTrainsList(fs.getTrainsDir());
    loadServersList(fs.getConfigDir());    

    // Единственный маршрут выбирается сразу: при старте лаунчера
    // подгружаются доступные для него поезда и сценарии
    if (ui->lwRoutes->count() > 0)
    {
        ui->lwRoutes->setCurrentRow(0);
    }
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MainWindow::loadRoutesList(const std::string &routesDir)
{
    QDir routes(QString(routesDir.c_str()));
    QDirIterator route_dirs(routes.path(), QStringList(), QDir::NoDotAndDotDot | QDir::Dirs);

    while (route_dirs.hasNext())
    {
        route_info_t route_info;
        route_info.route_dir_full_path = route_dirs.next();
        route_info.route_dir_name = route_dirs.fileName();

        // В список попадает только маршрут «Центральная детская железная
        // дорога» (папка volgodonskaya-salsk): остальные каталоги не читаются
        if (route_info.route_dir_name != kOnlyRouteDirName)
        {
            continue;
        }

        CfgReader cfg;

        if (cfg.load(route_info.route_dir_full_path + QDir::separator() + "description.xml"))
        {
            QString secName = "Route";

            cfg.getString(secName, "Title", route_info.route_title);
            cfg.getString(secName, "Description", route_info.route_description);
        }

        loadTrajectories(route_info);
        loadTrainPositions(route_info);
        loadScenarios(route_info);

        routes_info.emplace_back(std::move(route_info));
    }

    for (const route_info_t& route_info : routes_info)
    {
        ui->lwRoutes->addItem(route_info.route_title);
    }
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MainWindow::loadTrainsList(const std::string &trainsDir)
{
    QDir    trains(QString(trainsDir.c_str()));
    QDirIterator train_files(trains.path(), QStringList() << "*.xml", QDir::NoDotAndDotDot | QDir::Files);

    while (train_files.hasNext())
    {
        train_info_t train_info;
        QString fullPath = train_files.next();
        QFileInfo fileInfo(fullPath);

        train_info.train_config_path = fileInfo.baseName();

        // В список попадает только ТУ10М-001 (tu10-test.xml): остальные
        // конфиги поездов не читаются
        if (train_info.train_config_path != kOnlyTrainConfigName)
        {
            continue;
        }

        CfgReader cfg;

        if (cfg.load(fullPath))
        {
            QString secName = "Common";

            cfg.getString(secName, "Title", train_info.train_title);
            cfg.getString(secName, "Description", train_info.description);
        }

        trains_info.push_back(train_info);
        ui->lwTrains->addItem(train_info.train_title);
    }
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MainWindow::loadServersList(const std::string &cfgDir)
{
    // Список сохранённых серверов читается для справки: на вкладке
    // «Сетевая игра» его виджета больше нет
    saved_servers.clear();

    saved_servers_path = QString(cfgDir.c_str()) + QDir::separator() + QString(SAVED_SERVERS_FILE.c_str());
    CfgReader cfg;
    if (cfg.load(saved_servers_path))
    {
        QDomNode server_node = cfg.getFirstSection("Server");
        while (!server_node.isNull())
        {
            server_info_t server = server_info_t();

            QString tmp_host_address = "";
            int tmp_port = 0;

            cfg.getString(server_node, "Name", server.server_name);

            if (cfg.getString(server_node, "HostAddr", tmp_host_address))
                server.setHostAddress(tmp_host_address);

            if (cfg.getInt(server_node, "port", tmp_port))
                server.ipv4_port = static_cast<uint16_t>(tmp_port);

            saved_servers.insert(server.server_name, server);

            server_node = cfg.getNextSection();
        }
    }

    if (saved_servers.empty())
    {
        server_info_t local_server = server_info_t();
        saved_servers.insert(local_server.server_name, local_server);
    }
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MainWindow::loadTrajectories(route_info_t &route_info)
{
    route_info.trajectrories.clear();

    QString traj_dir_path = route_info.route_dir_full_path + QDir::separator() +
                            "topology" + QDir::separator() +
                            "trajectories";

    QDir traj_dir(traj_dir_path);
    QDirIterator traj_files(traj_dir.path(), QStringList() << "*.traj", QDir::NoDotAndDotDot | QDir::Files);
    while (traj_files.hasNext())
    {
        trajectory_info_t traj_info;
        QString fullPath = traj_files.next();
        QFileInfo fileInfo(fullPath);
        traj_info.name = fileInfo.baseName();
        route_info.trajectrories.push_back(traj_info);
    }
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MainWindow::loadTrainPositions(route_info_t &route_info)
{
    route_info.fwd_train_positions.clear();
    route_info.bwd_train_positions.clear();

    QString path = route_info.route_dir_full_path + QDir::separator() +
                   "topology" + QDir::separator() +
                   "waypoints.conf";

    QFile waypoints_file(path);

    if (!waypoints_file.open(QIODevice::ReadOnly))
    {
        return;
    }

    QTextStream stream(&waypoints_file);

    while (!stream.atEnd())
    {
        QString line = stream.readLine();
        QStringList tokens = line.split('\t');

        train_position_t tp;
        tp.name = tokens[0];
        tp.trajectory_name = tokens[1];
        tp.direction = tokens[2].toInt();
        tp.traj_coord = tokens[3].toDouble();
        tp.railway_coord = tokens[4].toDouble();

        if (tp.direction > 0)
        {
            route_info.fwd_train_positions.push_back(tp);
        }
        else
        {
            route_info.bwd_train_positions.push_back(tp);
        }
    }
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MainWindow::loadScenarios(route_info_t &route_info)
{
    route_info.scenarios.clear();

    QString scenarios_path = route_info.route_dir_full_path + QDir::separator()
                             + "scenarios";

    scenarios_path = QDir::toNativeSeparators(scenarios_path);

    QDir scenarios_dir(scenarios_path);

    if (!scenarios_dir.exists())
    {
        return;
    }

    // Перебираем все подкаталоги в папке scenarios данного маршрута
    QDirIterator it(scenarios_path, QDir::Dirs | QDir::NoDotAndDotDot);

    while (it.hasNext())
    {
        // Проверяем наличие в найденном подкаталоге файла main.lua
        QString abs_path = it.next();
        QString main_path = QDir::toNativeSeparators(abs_path + QDir::separator() + "main.lua");
        QFile main_file(main_path);

        if (main_file.exists())
        {
            scenario_t scn;

            // И только в случае наличия такового - добавляем каталог в список
            // доступных сценариев
            scn.scenario_name = scenarios_dir.relativeFilePath(abs_path);

            // В список попадает только сценарий magistral-tu10: остальные
            // (Train_6813, Train_6814) не добавляются
            if (scn.scenario_name.compare(kOnlyScenarioName, Qt::CaseInsensitive) != 0)
            {
                continue;
            }

            // Пропускаем startup-сценарий, чтобы юзеру глаза не мозолил
            if (scn.scenario_name == STARTUP_SCN_SUBDIR)
            {
                continue;
            }

            // Читаем описание сценария из README.md
            QString desc_path = QDir::toNativeSeparators(abs_path + QDir::separator() + "README.md");
            scn.scenario_description = loadScenarioDescription(desc_path);

            route_info.scenarios.push_back(scn);
        }
    }
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
QString MainWindow::loadScenarioDescription(QString path)
{
    QString desc = "";

    QFile file(path);

    if (file.open(QIODevice::ReadOnly | QIODevice::Text))
    {
        desc = QString::fromUtf8(file.readAll());
    }

    return desc;
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MainWindow::clearActiveTrainsList()
{
    if (!is_start_button_to_stop_server)
        ui->pbStartServer->setEnabled(false);



    active_trains.clear();

    while (tbActiveTrains->count() > 0)
    {
        const TrainWaypointWidget *tww = dynamic_cast<TrainWaypointWidget *>(tbActiveTrains->widget(0));
        disconnect(tww, &TrainWaypointWidget::activeTrainChanged,
                   this, &MainWindow::slotUpdateActiveTrains);
        disconnect(tww, &TrainWaypointWidget::trainConfigChanged,
                   this, &MainWindow::slotTrainConfigChanged);

        tbActiveTrains->removeItem(0);
    }
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MainWindow::reloadScenariosList()
{
    ui->cbScenario->clear();

    // Пункт «Не выбран» больше не добавляется: в списке только сценарий
    // magistral-tu10 (фильтр в loadScenarios)
    // Отображаемый текст отличается от технического имени: техническое имя
    // (magistral-tu10) хранится в itemData и уходит в аргумент --scenario=
    const QString display_name = tr("Демонстрационный");
    for (auto& sc : routes_info[selected_route_idx].scenarios)
    {
        ui->cbScenario->addItem(display_name, sc.scenario_name);
    }

    // Единственный сценарий выбирается по умолчанию: сразу подгружается его
    // описание в поле «Описание сценария»
    if (ui->cbScenario->count() > 0)
    {
        ui->cbScenario->setCurrentIndex(0);
        slotOnScenarioSelection(ui->cbScenario->currentIndex());
    }
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MainWindow::showTrainsConfigTip()
{
    if (trainsConfigTip != nullptr)
    {
        return;
    }

    QVBoxLayout *layout = qobject_cast<QVBoxLayout *>(ui->frame->layout());

    if (layout == nullptr)
    {
        layout = new QVBoxLayout(ui->frame);
    }

    layout->setAlignment(Qt::AlignCenter);

    trainsConfigTip = new QLabel(tr("Trains positions are defined in scenario"), ui->frame);
    trainsConfigTip->setAlignment(Qt::AlignCenter);

    layout->addWidget(trainsConfigTip);
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MainWindow::hideTrainsConfigsTip()
{
    if (trainsConfigTip == nullptr)
    {
        return;
    }

    QVBoxLayout *layout = qobject_cast<QVBoxLayout *>(ui->frame->layout());

    if (layout == nullptr)
    {
        return;
    }

    layout->removeWidget(trainsConfigTip);
    trainsConfigTip->deleteLater();
    trainsConfigTip = nullptr;

    layout->deleteLater();
    layout = nullptr;
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
QString getCenteredHtml(QString msg, QString color = "#ff6b6b")
{
    if (color.isEmpty())
        return QString("<p style='text-align: center;'>%1</p>").arg(msg);

    return QString("<p style='text-align: center; color: %1;'>%2</p>")
        .arg(color, msg);
}

//------------------------------------------------------------------------------
// Контекст сессии для протокола ИИ-инструктора: deploy\ai\trip_session.json.
// Лаунчер пишет его перед запуском симулятора («Демонстрационный рейс» -
// стартовый сценарий, иначе - название выбранного сценария). Модуль при
// выгрузке дописывает сценарий и локомотив в last_trip.json.
//------------------------------------------------------------------------------
void MainWindow::writeTripSessionStart(const QString &scenario)
{
    // Человеческий заголовок сценария: у стартового - «Демонстрационный рейс»
    QString scenario_title = scenario;
    if (scenario.compare(STARTUP_SCN_SUBDIR, Qt::CaseInsensitive) == 0)
    {
        scenario_title = tr("Демонстрационный рейс");
    }

    QJsonObject root;
    root["type"]       = QStringLiteral("magistral-trip-session");
    root["version"]    = 1;
    root["started_at"] = QDateTime::currentDateTime().toString(Qt::ISODate);
    root["scenario"]   = scenario;
    root["scenario_title"] = scenario_title;
    root["locomotive"] = QStringLiteral("ТУ10");
    root["loco_id"]    = "ТУ10-001";

    // Параметры конкретного учебного рейса. Для magistral-tu10 целевая точка —
    // путь 1 станции Саловский (track_sal_p1, координата 967): длина по
    // топологии от старта на peregon1_103km-vol_6-n (coord 1150) до неё
    // составляет 16 118,5 м. За 800 м до цели действует ограничение 20 км/ч.
    if (scenario.compare(QStringLiteral("magistral-tu10"), Qt::CaseInsensitive) == 0)
    {
        root["train_number"]         = QStringLiteral("6402");
        root["departure_station"]    = QStringLiteral("Волгодонская");
        root["arrival_station"]      = QStringLiteral("Саловский");
        root["target_distance_m"]    = 16118.5;
        root["approach_distance_m"]  = 800.0;
        root["approach_speed_kmh"]   = 20.0;
        root["route"]                = QStringLiteral("Волгодонская — Саловский (путь 1)");
    }

    const QDir ai(instructorAIDir());
    QDir().mkpath(ai.absolutePath());

    // Атомарно: модуль tu10-head может читать файл уже через секунду
    QFile f(ai.absoluteFilePath(QStringLiteral("trip_session.json.tmp")));
    if (f.open(QIODevice::WriteOnly | QIODevice::Truncate))
    {
        f.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
        f.flush();
        f.close();
        QFile::remove(ai.absoluteFilePath(QStringLiteral("trip_session.json")));
        if (!QFile::rename(ai.absoluteFilePath(QStringLiteral("trip_session.json.tmp")),
                           ai.absoluteFilePath(QStringLiteral("trip_session.json"))))
        {
            QFile::copy(ai.absoluteFilePath(QStringLiteral("trip_session.json.tmp")),
                        ai.absoluteFilePath(QStringLiteral("trip_session.json")));
            QFile::remove(ai.absoluteFilePath(QStringLiteral("trip_session.json.tmp")));
        }
    }
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MainWindow::gpuDiagnostics()
{
    // Получаем список GPU
    auto status = getInfoGPUs(gpus_info);

    start_viewer_allowed = false;
    ui->tbLogGPU->clear();

    switch (status)
    {
    case GPU_STATE_VULKAN_LOADER_NOT_FOUND_ERROR:
        {
        ui->tbLogGPU->setHtml(getCenteredHtml(tr("Start graphics client is impossible: missing Vulkan loader in your system. Check that you have lastest version of driver for your GPU from offcial vendor site.")));
            break;
        }
    case GPU_STATE_VK_INSTANCE_ERROR:
        {
            ui->tbLogGPU->setHtml(getCenteredHtml(tr("Start graphics client is impossible: can not create vkInstance. Check that you have lastest version of driver for your GPU from offcaial vendor site.")));
            break;
        }

    case GPU_STATE_VK_ENUM_PHYSICAL_DEVICE_ERROR:
        {
            ui->tbLogGPU->setHtml(getCenteredHtml(tr("Start graphics client is impossible: GPU driver error, can't get information about GPUs. Check that you have lastest version of driver for your GPU from offcial vendor site")));
            break;
        }

    case GPU_STATE_NO_CAPABLE_DEVICES_ERROR:
        {
            ui->tbLogGPU->setHtml(getCenteredHtml(tr("Start graphics client is impossible: not find GPU devices capable with Vulkan API.")));
            break;
        }

    case GPU_STATE_GET_DEVICES_LIST_ERROR:
        {
            ui->tbLogGPU->setHtml(getCenteredHtml(tr("Start graphics client is impossible: GPU driver error, can't get GPUs list. Check that you have lastest version of driver for your GPU from offcial vendor site")));
            break;
        }

    case GPU_STATE_READY:
        {
            if (gpus_info.empty())
            {
                break;
            }

            // последний рубеж - проверка версии ОС. На тот случай, когда устройство
            // надежно детектируется как Vulkan-совместимое, но на заведомо совместимом обрудовании
            // не запускает и падает вьювер, а драйверы не хотят устанавливаться
            // жалуясь на версию ОС.
            // TODO: протестировать это!!! иначе огребем от юзеров по полной!
            size_t valid_gpus_count = 0;            
            std::vector<size_t> devices_with_problems;

            for (size_t i = 0; i < gpus_info.size(); ++i)
            {
                if (checkOperationSystemVersion(gpus_info[i].vendorID, winver, gpus_info[i].nameOS))
                {
                    ++valid_gpus_count;
                }
                else
                {
                    devices_with_problems.push_back(i);
                }
            }

            if (valid_gpus_count == 0)
            {
                ui->tbLogGPU->setHtml(getCenteredHtml(tr("Start graphics client is impossible: You operation system %1 is not capable with modern direvers of all your devices. Please, update you operation system").arg(gpus_info[0].nameOS)));
                return;
            }

            if (!devices_with_problems.empty())
            {
                QString devList = "";
                for (auto i : devices_with_problems)
                {
                    devList += gpus_info[i].deviceName + ", ";
                    ui->tbLogGPU->setHtml(getCenteredHtml(tr("WARNING: You devices ") + devList + tr(" may have a problems with start graphics client, becourse modern drivers for them not capable with your OS version"), "#ffff00"));
                }
            }

            start_viewer_allowed = true;

            if (settingsWindow != nullptr)
            {
                setSettingsGPU(gpus_info);
            }

            break;
        }
    }
}


//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MainWindow::createToolsMenu()
{
    CfgReader cfg;
    FileSystem &fs = FileSystem::getInstance();
    std::string cfg_dir = fs.getConfigDir();
    std::string cfg_path = fs.combinePath(cfg_dir, "launcher.xml");

    if (!cfg.load(QString(cfg_path.c_str())))
    {
        return;
    }

    auto secNode = cfg.getFirstSection("Tool");

    QString binPath = QDir::toNativeSeparators(QString(fs.getBinaryDir().c_str()));

    while (!secNode.isNull())
    {
        QString toolName;
        cfg.getString(secNode, "Name", toolName);

        if (toolName.isEmpty())
        {
            secNode = cfg.getNextSection();
            continue;
        }

        QString toolPath = binPath + QDir::separator() + toolName + EXE_EXP;

        QFile toolFile(toolPath);

        if (!toolFile.exists())
        {
            secNode = cfg.getNextSection();
            continue;
        }

        QProcess *proc = new QProcess(this);
        configureQuietProcess(*proc);
        proc->setWorkingDirectory(binPath);
        proc->setProgram(toolPath);

        QString args_str;
        cfg.getString(secNode, "CommandLine", args_str);
        QStringList args = args_str.split(' ');

        if (!args.empty())
        {
            proc->setArguments(args);
        }

        QString description;
        cfg.getString(secNode, "Description", description);

        if (description.isEmpty())
        {
            description = toolName;
        }

        toolProcs.push_back(proc);

        QAction *action = new QAction(description);

        connect(action, &QAction::triggered, this, [this](){

            QAction *ac = qobject_cast<QAction *>(sender());

            if (ac == nullptr)
            {
                return;
            }

            int idx = ui->menuTools->actions().indexOf(ac);

            if (idx >= 0 && idx < toolProcs.size())
            {
                if (toolProcs[idx] != nullptr && toolProcs[idx]->state() != QProcess::Running)
                {
                    toolProcs[idx]->start();
                }
            }
        });

        ui->menuTools->addAction(action);

        // Меню инструментов появляется с первым загруженным инструментом,
        // и вместе с ним показывается строка меню (без инструментов она
        // скрыта, чтобы не занимать место)
        ui->menuTools->menuAction()->setVisible(true);
        ui->menuBar->setVisible(true);

        secNode = cfg.getNextSection();
    }
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MainWindow::centerWindow(QWidget *window)
{
    if (!window || !window->parentWidget())
    {
        return;
    }

    QRect parentRect = window->parentWidget()->geometry();
    QRect myRect = window->geometry();
    int x = parentRect.x() + (parentRect.width() - myRect.width()) / 2;
    int y = parentRect.y() + (parentRect.height() - myRect.height()) / 2;
    window->move(x, y);
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MainWindow::updateOptions(FieldsDataList &fd_options)
{}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MainWindow::applyOptions(FieldsDataList &fd_options, Ui::MainWindow *ui)
{}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MainWindow::loadActiveTrainsList()
{
    // TODO: Разные типы с size_t
    if ((selected_route_idx < 0) || (selected_route_idx >= routes_info.size()))
    {
        return;
    }

    reloadScenariosList();

    slotUpdateActiveTrains();
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MainWindow::saveOptions(const FieldsDataList &fd_options) const
{
    CfgEditor editor;

    editor.editFile(settings_path, "Launcher", fd_options);
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MainWindow::startSimulator()
{
    if (selectedRouteDirName.isEmpty())
    {
        return;
    }

    bool reset_start_config = false;

    slotUpdateActiveTrains(reset_start_config);

    if (active_trains.empty() && selected_scenario_idx < 0)
    {
        return;
    }

    QStringList args;
    args.clear();

    args << "--route=" + selectedRouteDirName;

    const QTime departure = departureTime->currentData().toTime();
    QDate start_date_now = QDate::currentDate();
    server_date_t start_date = server_date_t(
        static_cast<int16_t>(start_date_now.year()),
        static_cast<uint8_t>(start_date_now.month()),
        static_cast<uint8_t>(start_date_now.day()));
    server_time_t start_time = server_time_t(
        departure.hour(), departure.minute(), 0, 0);
    std::int64_t start_datetime = simulator_time_t(start_date, start_time).data();

    args << "--start=" + QString::number(start_datetime);

    if (selected_scenario_idx >= 0)
    {
        // Техническое имя сценария берётся из itemData (в списке показывается
        // «Демонстрационный»); запасной путь — имя из routes_info
        QString scenario_name = ui->cbScenario->itemData(ui->cbScenario->currentIndex()).toString();
        if (scenario_name.isEmpty())
        {
            scenario_name =
                routes_info[selected_route_idx].scenarios[selected_scenario_idx].scenario_name;
        }
        args << "--scenario=" + scenario_name;
        // Контекст рейса для протокола инструктора пишем при любом запуске,
        // в том числе с выбранным сценарием (иначе trip_session.json не
        // создавался вовсе).
        writeTripSessionStart(scenario_name);
    }
    else
    {
        auto scnCode = createTmpScenarioCode(active_trains);
        createScenario(selectedRouteDirName, scnCode);
        args << "--scenario=" + STARTUP_SCN_SUBDIR;
        writeTripSessionStart(tr("Учебный старт"));
    }

    const FileSystem &fs = FileSystem::getInstance();
    QString simPath = SIMULATOR_NAME + EXE_EXP;

    // Гарантированно завершаем прежнюю сессию: старое окно viewer/симулятора
    // не должно висеть рядом с новым (локальный режим).
    if (simulatorProc.state() != QProcess::NotRunning)
    {
        terminateProcess(&simulatorProc);
    }

    if (viewerProc.state() != QProcess::NotRunning)
    {
        terminateProcess(&viewerProc);
    }

#ifdef Q_OS_WIN
    // Прежняя диспетчерская карта не должна оставаться висеть. viewer.exe и
    // simulator.exe по имени не убиваем: чужие экземпляры (другая копия
    // игры/сессия) не должны завершаться этим лаунчером.
    terminateProcessesByName(ROUTE_MAP_NAME + EXE_EXP);

    // Прежний сервис ДСП: завершаем kill-файлом именно в deploy\ai (рядом с
    // radio_dsp.py) и ждём выхода старого процесса, чтобы новый не делил с
    // ним микрофон и выход TTS. Файл в routes\ai сервис не видит.
    {
        const QString ai_dir = radioAIDir();
        const QString kill_path = ai_dir + QStringLiteral("/radio_service_kill");
        const QString pid_path = ai_dir + QStringLiteral("/radio_dsp.pid");

        if (radioPidAlive(pid_path))
        {
            QFile kill(kill_path);
            if (kill.open(QIODevice::WriteOnly | QIODevice::Truncate))
            {
                kill.write(QDateTime::currentDateTime().toString(Qt::ISODate).toUtf8());
                kill.close();
            }
            // Сервис сам удаляет pid-файл и kill-файл при выходе.
            for (int i = 0; i < 40 && radioPidAlive(pid_path); ++i)
            {
                QThread::msleep(100);
            }
        }
        // Остатки kill-файла не должны завершить новый сервис.
        QFile::remove(kill_path);
    }

    // Пока окно VSG ещё не создано, панель задач показывает иконку из
    // notification-области процесса viewer (см. viewer/src/main.cpp)
#endif

    // --- Рация ДСП: тихий запуск локального голосового сервиса ----------
    // Python-скрипт deploy\ai\radio_dsp.py стартует сразу при нажатии
    // «Запуск» (CREATE_NO_WINDOW, рабочий каталог deploy\ai). Каждая попытка
    // пишется в deploy\ai\radio_ctl.log.
    {
        const QString radio_dir = radioAIDir();

        // kill-файл от прошлой сессии не должен завершить новый сервис.
        // Старый сервис уже остановлен выше (kill-файл + ожидание pid).
        QFile::remove(radio_dir + QStringLiteral("/radio_service_kill"));

        if (radioProc.state() != QProcess::NotRunning)
        {
            terminateProcess(&radioProc);
        }

        startRadioService();
    }

    simulatorProc.setWorkingDirectory(QString(fs.getBinaryDir().c_str()));
    simulatorProc.start(QString::fromStdString(fs.getBinaryDir()) + '/' + simPath, args);
}

//------------------------------------------------------------------------------
// Каталог обмена рации: <deploy>\ai рядом с radio_dsp.py. Ищем вверх от
// каталога exe лаунчера (deploy\bin) и от рабочего каталога, чтобы путь не
// зависел от того, откуда запущен launcher.exe.
//------------------------------------------------------------------------------
QString MainWindow::radioAIDir() const
{
    const QStringList starts = { QDir(QString::fromStdString(
                                           FileSystem::getInstance().getRouteRootDir())).absolutePath(),
                                 QCoreApplication::applicationDirPath(),
                                 QDir::currentPath() };

    for (const QString &start : starts)
    {
        QDir dir(start);
        for (int level = 0; level < 6; ++level)
        {
            if (QFileInfo::exists(dir.absoluteFilePath(QStringLiteral("ai/radio_dsp.py"))))
            {
                return QDir::cleanPath(dir.absoluteFilePath(QStringLiteral("ai")));
            }
            if (!dir.cdUp())
            {
                break;
            }
        }
    }

    // Каталог ещё не создан: стандартная раскладка deploy\bin -> deploy\ai
    const QString fallback = QDir(QCoreApplication::applicationDirPath())
            .absoluteFilePath(QStringLiteral("../ai"));
    return QDir::cleanPath(fallback);
}

//------------------------------------------------------------------------------
// Сервис ДСП уже работает? Проверяем radio_dsp.pid и живость процесса.
//------------------------------------------------------------------------------
bool MainWindow::isRadioServiceRunning() const
{
    return radioPidAlive(radioAIDir() + QStringLiteral("/radio_dsp.pid"));
}

//------------------------------------------------------------------------------
// Запуск сервиса дежурного: python -u <deploy>\ai\radio_dsp.py напрямую,
// в тихом фоновом режиме (CREATE_NO_WINDOW), рабочий каталог deploy\ai.
// Статус запуска пишется в deploy\ai\radio_ctl.log.
//------------------------------------------------------------------------------
qint64 MainWindow::startRadioService()
{
    const QString radio_dir = radioAIDir();
    QDir().mkpath(radio_dir);

    auto ctl_log = [&radio_dir](const QString &text)
    {
        QFile f(radio_dir + QStringLiteral("/radio_ctl.log"));
        if (f.open(QIODevice::WriteOnly | QIODevice::Append))
        {
            f.write(QStringLiteral("%1 launcher: %2\n")
                    .arg(QDateTime::currentDateTime().toString(Qt::ISODate), text)
                    .toUtf8());
            f.close();
        }
    };

    // Сервис уже работает (pid жив) - второй экземпляр не нужен: он занял бы
    // тот же микрофон и выход TTS.
    if (isRadioServiceRunning())
    {
        ctl_log(QStringLiteral("service already running (pid file alive)"));
        return 0;
    }

    if (radioProc.state() != QProcess::NotRunning)
    {
        return 0;
    }

    const QString script = radio_dir + QStringLiteral("/radio_dsp.py");
    QString python = radioPythonExecutable();
#ifdef Q_OS_WIN
    if (python.endsWith(QStringLiteral("python.exe"), Qt::CaseInsensitive))
    {
        const QString pythonw = python.left(python.size() - 10) + QStringLiteral("pythonw.exe");
        if (QFileInfo::exists(pythonw)) python = pythonw;
    }
#endif

    ctl_log(QStringLiteral("start: cwd=%1 ai_dir=%2 python=%3")
            .arg(QDir::currentPath(), radio_dir, python));

    if (!QFileInfo::exists(script))
    {
        ctl_log(QStringLiteral("service script not found: %1").arg(script));
        return 0;
    }

    radioProc.setProgram(python);
    radioProc.setArguments(QStringList() << QStringLiteral("-u") << script);
    radioProc.setWorkingDirectory(radio_dir);
    radioProc.setProcessChannelMode(QProcess::ForwardedChannels);
    radioProc.start();

    const qint64 pid = radioProc.processId();
    ctl_log(QStringLiteral("python %1 -u %2 -> start requested (pid %3)")
            .arg(python, script).arg(pid));

    // Контроль: если за 8 с сервис не записал radio_dsp.pid, запускаем ещё раз.
    const QString pid_path = radio_dir + QStringLiteral("/radio_dsp.pid");
    QTimer::singleShot(8000, this, [this, radio_dir, pid_path, script, python, ctl_log]()
    {
        if (QFileInfo::exists(pid_path) || radioProc.state() != QProcess::NotRunning)
        {
            ctl_log(QStringLiteral("service pid file present"));
            return;
        }

        ctl_log(QStringLiteral("no pid in 8 s -> direct python retry"));
        qint64 retry_pid = 0;
        QProcess retry;
        configureQuietProcess(retry);
        retry.setProgram(python);
        retry.setArguments(QStringList() << QStringLiteral("-u") << script);
        retry.setWorkingDirectory(radio_dir);
        const bool ok = retry.startDetached(&retry_pid);
        ctl_log(QStringLiteral("retry python -> %1 (pid %2)")
                .arg(ok ? QStringLiteral("ok") : QStringLiteral("failed"))
                .arg(retry_pid));
    });

    return pid;
}

//------------------------------------------------------------------------------
// Корректное завершение: сервис получает terminate и удаляет свои pid-файлы.
//------------------------------------------------------------------------------
void MainWindow::stopRadioService()
{
    if (radioProc.state() != QProcess::NotRunning)
    {
        terminateProcess(&radioProc);
    }
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MainWindow::startViewer(bool local)
{
    if (!start_viewer_allowed)
    {
        return;
    }

    server_info_t server;
    if (local)
    {
        server = server_info_t();
    }
    // Вкладка «Сетевая игра» убрана, поэтому нелокальный запуск всегда
    // использует адрес по умолчанию из server_info_t()

    QStringList args;
    args << "--host-address" << server.getHostAddress();
    args << "--port" << QString::number(server.ipv4_port);

    const FileSystem &fs = FileSystem::getInstance();
    QString viewerPath = VIEWER_NAME + EXE_EXP;

    if (local)
    {
        // Закрываем предыдущий viewer, чтобы не открывалось второе окно
        if (viewerProc.state() != QProcess::NotRunning)
        {
            terminateProcess(&viewerProc);
        }

#ifdef Q_OS_WIN
        terminateProcessesByName(VIEWER_NAME + EXE_EXP);
#endif

        viewerProc.setWorkingDirectory(QString(fs.getBinaryDir().c_str()));
        viewerProc.start(QString::fromStdString(fs.getBinaryDir()) + '/' + viewerPath, args);
    }
    else
    {
        QProcess *proc = new QProcess;
        connect(proc, &QProcess::finished, this, &MainWindow::slotAdditionalProcFinished);
        proc->setWorkingDirectory(QString(fs.getBinaryDir().c_str()));
        configureGuiProcess(*proc);
        proc->start(QString::fromStdString(fs.getBinaryDir()) + '/' + viewerPath, args);
    }
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MainWindow::startMap(bool local)
{
    server_info_t server;
    if (local)
    {
        server = server_info_t();
    }
    // Вкладка «Сетевая игра» убрана: нелокальный запуск использует
    // адрес по умолчанию из server_info_t()

    QStringList args;
    args << "--host-address" << server.getHostAddress();
    args << "--port" << QString::number(server.ipv4_port);

    const FileSystem &fs = FileSystem::getInstance();
    QString mapPath = ROUTE_MAP_NAME + EXE_EXP;

    if (local)
    {
        mapProc.setWorkingDirectory(QString(fs.getBinaryDir().c_str()));
        mapProc.start(QString::fromStdString(fs.getBinaryDir()) + '/' + mapPath, args);
    }
    else
    {
        QProcess *proc = new QProcess;
        configureGuiProcess(*proc);
        connect(proc, &QProcess::finished, this, &MainWindow::slotAdditionalProcFinished);
        proc->setWorkingDirectory(QString(fs.getBinaryDir().c_str()));
        proc->start(QString::fromStdString(fs.getBinaryDir()) + '/' + mapPath, args);
    }
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
bool MainWindow::isStartRouteMapEnabled() const
{
    // Приоритет - значение, применённое кнопкой «Применить» в текущем сеансе
    // (start_route_map_enabled): файл settings.xml может ещё не содержать
    // ключа (CfgEditor::editFile не создаёт новые узлы), а галочку при этом
    // пользователь уже поставил.
    // fd_list заполнен (настройки графики уже загружались): start_route_map_enabled
    // синхронизирован с ним при загрузке и обновляется при «Применить».
    if (!fd_list.isEmpty())
    {
        return start_route_map_enabled;
    }

    // Настройка хранится в settings.xml (секция Viewer), где также лежат
    // параметры графики viewer. Отсутствие ключа = карта не открывается.
    FileSystem &fs = FileSystem::getInstance();
    std::string cfg_dir = fs.getConfigDir();
    std::string cfg_path = fs.combinePath(cfg_dir, "settings.xml");

    CfgReader cfg;

    if (!cfg.load(QString(cfg_path.c_str())))
    {
        return false;
    }

    bool enabled = false;
    cfg.getBool(QString("Viewer"), START_WITH_ROUTE_MAP, enabled);

    return enabled;
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MainWindow::loadSettingsGUI()
{
    FileSystem &fs = FileSystem::getInstance();
    std::string cfg_dir = fs.getConfigDir();
    std::string cfg_path = fs.combinePath(cfg_dir, "gui-settings.xml");

    CfgReader cfg;

    if ( cfg.load(QString(cfg_path.c_str())) )
    {
        QString secName = "GUISettings";
        QString theme_name = "";

        if (!cfg.getString(secName, "Theme", theme_name))
        {
            theme_name = "dark-jedy";
        }

        std::string theme_dir = fs.getThemeDir();
        std::string theme_path = fs.combinePath(theme_dir, theme_name.toStdString() + ".qss");
        QString style_sheet = readStyleSheet(QString(theme_path.c_str()));

        this->setStyleSheet(style_sheet);
    }
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MainWindow::loadConfig()
{
    FileSystem &fs = FileSystem::getInstance();
    std::string cfg_dir = fs.getConfigDir();
    std::string cfg_path = fs.combinePath(cfg_dir, "launcher.xml");

    CfgReader cfg;

    if ( cfg.load(QString(cfg_path.c_str())) )
    {
        QString secName = "Launcher";
        QString theme_name = "";

        if (!cfg.getString(secName, "Theme", theme_name))
        {
            theme_name = "dark-jedy";
        }

        std::string theme_dir = fs.getThemeDir();
        std::string theme_path = fs.combinePath(theme_dir, theme_name.toStdString() + ".qss");
        QString style_sheet = readStyleSheet(QString(theme_path.c_str()));

        this->setStyleSheet(style_sheet);

        cfg.getInt(secName, "MinWinver", winver.majorVer);
        cfg.getInt(secName, "MinWinBuild_NVIDIA", winver.buildNvidia);
        cfg.getInt(secName, "MinWinBuild_AMD", winver.buildAMD);
        cfg.getInt(secName, "MinWinBuild_INTEL", winver.buildIntel);

        settings_path = QString(cfg_path.c_str());

        updateOptions(fd_options);
    }
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MainWindow::slotRouteSelection()
{
    int route_idx = ui->lwRoutes->currentRow();
    if (selected_route_idx == route_idx)
        return;

    // Очистка выбранных активных поездов
    clearActiveTrainsList();
    ui->ptRouteDescription->clear();

    if (route_idx == -1)
    {
        selected_route_idx = -1;
        return;
    }

    selectedRouteDirName = routes_info[route_idx].route_dir_name;
    ui->ptRouteDescription->appendPlainText(routes_info[route_idx].route_description);

    trajectrories = &routes_info[route_idx].trajectrories;
    fwd_train_positions = &routes_info[route_idx].fwd_train_positions;
    bwd_train_positions = &routes_info[route_idx].bwd_train_positions;

    // Загрузка предыдущих выбранных активных поездов
    selected_route_idx = route_idx;
    loadActiveTrainsList();


}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MainWindow::slotTrainSelection()
{
    const int row = ui->lwTrains->currentRow();
    if (row < 0 || row >= static_cast<int>(trains_info.size()))
    {
        return;
    }

    size_t item_idx = static_cast<size_t>(row);

    ui->ptTrainDescription->clear();
    selectedTrain = trains_info[item_idx].train_config_path;
    ui->ptTrainDescription->appendPlainText(trains_info[item_idx].description);


}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MainWindow::slotAddActiveTrain()
{
    if (ui->lwRoutes->currentRow() < 0)
        return;

    TrainWaypointWidget *tww = new TrainWaypointWidget(&trains_info,
                                                       trajectrories,
                                                       fwd_train_positions,
                                                       bwd_train_positions,
                                                       &icon_ok,
                                                       &icon_cancel,
                                                       &icon_warn,
                                                       this);

    int train_idx = ui->lwTrains->currentRow();
    if ((tww->cbTrainConfigSelect->count() > train_idx) && (train_idx >= 0))
        tww->cbTrainConfigSelect->setCurrentIndex(train_idx + 1);

    int new_item_idx = tbActiveTrains->addItem(tww, tww->getTrainName());
    tbActiveTrains->setCurrentIndex(new_item_idx);
    connect(tww, &TrainWaypointWidget::activeTrainChanged,
               this, &MainWindow::slotUpdateActiveTrains);
    connect(tww, &TrainWaypointWidget::trainConfigChanged,
            this, &MainWindow::slotTrainConfigChanged);

    slotUpdateActiveTrains();

    ui->cbScenario->setEnabled(false);
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MainWindow::slotDeleteActiveTrain()
{
    if (tbActiveTrains->count() <= 0)
    {
        return;
    }

    int cur = tbActiveTrains->currentIndex();
    TrainWaypointWidget *tww = dynamic_cast<TrainWaypointWidget *>(tbActiveTrains->widget(cur));
    if (tww)
    {
        tbActiveTrains->removeItem(cur);
        disconnect(tww, &TrainWaypointWidget::activeTrainChanged,
                   this, &MainWindow::slotUpdateActiveTrains);
        disconnect(tww, &TrainWaypointWidget::trainConfigChanged,
                   this, &MainWindow::slotTrainConfigChanged);
        delete tww;
    }

    slotUpdateActiveTrains();    

    if (active_trains.size() == 0)
    {
        ui->cbScenario->setEnabled(true);
    }
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MainWindow::slotTrainConfigChanged()
{
    TrainWaypointWidget *tww = dynamic_cast<TrainWaypointWidget *>(sender());
    if (tww)
    {
        int idx = tbActiveTrains->indexOf(tww);
        if (idx == -1)
            return;

        tbActiveTrains->setItemText(idx, tww->getTrainName());

        int train_idx = tww->cbTrainConfigSelect->currentIndex() - 1;
        // TODO: Разные типы с size_t
        if ((train_idx >= 0) && (train_idx < trains_info.size()))
        {
            ui->lwTrains->setCurrentRow(train_idx, QItemSelectionModel::ClearAndSelect);
        }
    }
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MainWindow::slotUpdateActiveTrains(bool reset_start_config)
{
    (void)reset_start_config;

    active_trains.clear();

    int active_trains_count = tbActiveTrains->count();
    if (active_trains_count <= 0)
    {
        // Пустой список активных поездов не должен выключать «Запуск», если
        // уже выбран маршрут и сценарий: иначе после автоматического выбора
        // при старте кнопка остаётся тёмной до ручного повторного клика
        if (!is_start_button_to_stop_server)
            ui->pbStartServer->setEnabled(!selectedRouteDirName.isEmpty()
                                          && selected_scenario_idx >= 0);


        ui->cbScenario->setEnabled(true);

        return;
    }



    for (int i = 0; i < active_trains_count; ++i)
    {
        TrainWaypointWidget *tww = dynamic_cast<TrainWaypointWidget *>(tbActiveTrains->widget(i));
        if (tww)
        {
            active_train_t at = tww->getActiveTrainConfig();
            if (at.is_active)
            {
                active_trains.push_back(at);
                tbActiveTrains->setItemIcon(i, icon_ok);
            }
            else
            {
                tbActiveTrains->setItemIcon(i, icon_warn);
            }
        }
    }

    if (!is_start_button_to_stop_server)
        ui->pbStartServer->setEnabled(!active_trains.empty() || selected_scenario_idx >= 0);
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MainWindow::slotStartServerPressed()
{
    // Check button is stop running server mode
    if (is_start_button_to_stop_server)
    {
        terminateProcess(&simulatorProc);
        return;
    }

    // Check is route selected
    if (selectedRouteDirName.isEmpty())
    {
        return;
    }

    // Перед запуском обязательно фиксируем текущие параметры вкладки
    // «Настройки», чтобы viewer.exe прочитал именно их из settings.xml.
    if (!saveGraphicsSettingsFromUi()) {
        QMessageBox::warning(this, tr("МАГИСТРАЛЬ"),
            tr("Не удалось сохранить параметры экрана. Проверьте файл %1.").arg(graphics_settings_path));
        return;
    }
    startSimulator();
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MainWindow::slotSimulatorStarted()
{
    is_start_button_to_stop_server = true;
    ui->pbStartServer->setProperty("state", "stop");
    repolish(ui->pbStartServer);
    ui->pbStartServer->setText(tr("Остановка"));
    ui->pbStartServer->setEnabled(true);

    // Локальная сессия: открывается только 3D-окно кабины. Диспетчерская
    // карта запускается лишь при включённой настройке «Открывать
    // диспетчерскую карту» (settings.xml, Viewer/StartWithRouteMap;
    // по умолчанию выключена).
    startViewer();

    if (isStartRouteMapEnabled())
    {
        startMap();
    }
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MainWindow::slotViewerStarted()
{}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MainWindow::slotMapStarted()
{}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MainWindow::slotConnectViewerPressed()
{
    bool local = false;
    startViewer(local);
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MainWindow::slotConnectMapPressed()
{
    bool local = false;
    startMap(local);
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MainWindow::slotSimulatorFinished(int exitCode, QProcess::ExitStatus exitStatus)
{
    Q_UNUSED(exitCode)
    Q_UNUSED(exitStatus);

    is_start_button_to_stop_server = false;
    ui->pbStartServer->setProperty("state", QVariant());
    repolish(ui->pbStartServer);
    ui->pbStartServer->setText(tr("В путь"));

    if (active_trains.empty() || (ui->lwRoutes->currentRow() < 0))
    {
        ui->pbStartServer->setEnabled(false);
    }
    else
    {
        ui->pbStartServer->setEnabled(true);
    }

    if (selected_scenario_idx >= 0)
    {
        ui->pbStartServer->setEnabled(true);
    }
    if (viewerProc.state() != QProcess::NotRunning)
       terminateProcess(&viewerProc);

    if (mapProc.state() != QProcess::NotRunning)
        terminateProcess(&mapProc);

    // --- ИИ-инструктор: разбор последнего рейса -------------------------
    // Симулятор закрыт, модуль tu10-head.dll при выгрузке сохранил итоговую
    // телеметрию в deploy\ai\last_trip.json. Разбор запускаем сразу и тихо;
    // результат (оценка, журнал) инструктор пишет сам, а по завершении
    // процесса вкладка «Профиль» перечитывает данные автоматически.
    runInstructor(false);
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MainWindow::slotViewerFinished(int exitCode, QProcess::ExitStatus exitStatus)
{
    Q_UNUSED(exitCode)
    Q_UNUSED(exitStatus)

    if (simulatorProc.state() != QProcess::NotRunning)
        setFocusPolicy(Qt::StrongFocus);
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MainWindow::slotMapFinished(int exitCode, QProcess::ExitStatus exitStatus)
{
    Q_UNUSED(exitCode)
    Q_UNUSED(exitStatus)

    if (simulatorProc.state() != QProcess::NotRunning)
        setFocusPolicy(Qt::StrongFocus);
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MainWindow::slotAdditionalProcFinished(int exitCode, QProcess::ExitStatus exitStatus)
{
    Q_UNUSED(exitCode)
    Q_UNUSED(exitStatus)

    QProcess *proc = dynamic_cast<QProcess *>(sender());
    disconnect(proc, &QProcess::finished, this, &MainWindow::slotAdditionalProcFinished);
    delete proc;
}

//------------------------------------------------------------------------------
// Вкладка «Сетевая игра» убрана из интерфейса: её виджеты (список серверов,
// адрес, порт, имя, кнопка сохранения) удалены из mainwindow.ui. Слоты
// оставлены пустыми, чтобы не менять заголовок и не ломать существующие
// подключения; сетевой запуск по-прежнему возможен через startViewer(false)
// и startMap(false) с адресом по умолчанию.
//------------------------------------------------------------------------------
void MainWindow::slotSelectSavedServer(int idx)
{
    Q_UNUSED(idx);
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MainWindow::slotChangedServerSettings()
{
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MainWindow::slotSaveServer()
{
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MainWindow::slotOnScenarioSelection(int cur_idx)
{
    ui->tbScenarioDescription->clear();
    selected_scenario_idx = -1;

    // Список теперь без пункта «Не выбран»: индекс совпадает с номером
    // сценария в routes_info[selected_route_idx].scenarios
    if (cur_idx < 0
        || selected_route_idx < 0
        || selected_route_idx >= static_cast<int>(routes_info.size())
        || cur_idx >= static_cast<int>(routes_info[selected_route_idx].scenarios.size()))
    {
        ui->pbStartServer->setEnabled(false);
        hideTrainsConfigsTip();

        return;
    }

    QString desc = routes_info[selected_route_idx].scenarios[cur_idx].scenario_description;
    ui->tbScenarioDescription->setMarkdown(desc);

    selected_scenario_idx = cur_idx;

    // Кнопка «Запуск» не включается, пока не выбраны активные поезда
    // и игра не запущена (иначе её выключит clearActiveTrainsList при выборе
    // маршрута). Включение выполняет выбор поезда/сценария по готовности.
    if (!active_trains.empty() || is_start_button_to_stop_server)
    {
        ui->pbStartServer->setEnabled(true);
    }

    showTrainsConfigTip();

}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MainWindow::slotSaveTrainsConfigAsScenario()
{
    // Панель сохранения сценария убрана из интерфейса: сценарий
    // создаётся только через стартовый набор, ручного сохранения нет
    return;
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
QStringList MainWindow::createLuaSetTrain(size_t idx, const active_train_t &at)
{
    QStringList setTrainCode;
    setTrainCode.clear();

    QString varName = QString("train%1").arg(idx);

    setTrainCode.append(varName + QString(" = TrainData.new()"));
    setTrainCode.append(varName + QString(".name = \"%1\"").arg(idx));
    setTrainCode.append(varName + QString(".config = \"%1\"").arg(at.train_info.train_config_path));
    setTrainCode.append(varName + QString(".traj = \"%1\"").arg(at.train_position.trajectory_name));
    setTrainCode.append(varName + QString(".coord = %1").arg(at.train_position.traj_coord));
    setTrainCode.append(varName + QString(".dir = %1").arg(at.train_position.direction));

    if (at.is_autopilot_on)
    {
        setTrainCode.append(varName + QString(".auto = true"));
    }

    setTrainCode.append(QString("setTrain(%1)").arg(varName));

    return setTrainCode;
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
QStringList MainWindow::createTmpScenarioCode(const std::vector<active_train_t> &active_trains)
{
    QStringList scnCode;
    scnCode.clear();

    for (size_t i = 0; i < active_trains.size(); ++i)
    {
        scnCode += createLuaSetTrain(i, active_trains[i]);
        scnCode.append("\n");
    }

    return scnCode;
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MainWindow::createScenario(const QString &route_name,
                                const QStringList &scnCode,
                                const QString &scenario_name)
{
    if (scnCode.empty())
    {
        return;
    }

    const FileSystem &fs = FileSystem::getInstance();
    std::string route_path = fs.getRouteRootDir() + fs.separator()
                             + route_name.toStdString();

    QDir routeDir(route_path.c_str());

    if (!routeDir.exists())
    {
        return;
    }

    QString scn_subdir_name = "scenarios";

    if (!routeDir.exists(scn_subdir_name))
    {
        if (!routeDir.mkdir(scn_subdir_name))
        {
            return;
        }
    }

    std::string scenarios_path = route_path + fs.separator()
                                 + scn_subdir_name.toStdString();

    QDir scnDir(scenarios_path.c_str());

    if (!scnDir.exists(scenario_name))
    {
        if (!scnDir.mkdir(scenario_name))
        {
            return;
        }
    }

    std::string file_path = scenarios_path + fs.separator()
                            + scenario_name.toStdString()
                            + fs.separator() + "main.lua";

    QFile file(file_path.c_str());

    if (!file.open(QIODevice::Text | QIODevice::WriteOnly))
    {
        return;
    }

    QTextStream stream(&file);

    for (const auto &line : scnCode)
    {
        stream << line << "\n";
    }

    file.close();
}

//------------------------------------------------------------------------------
// Путь к фото звания машинист<N>.png: автономная копия рядом с launcher.exe
// (deploy\bin\assets), затем обновлённый файл на Рабочем столе пользователя.
//------------------------------------------------------------------------------
QString MainWindow::rankPhotoPath(const int photo) const
{
    const QString file_name = QStringLiteral("машинист%1.png").arg(photo);

    QStringList candidates = {
        QDir(QCoreApplication::applicationDirPath())
            .absoluteFilePath(QStringLiteral("assets/") + file_name),
        QDir(QCoreApplication::applicationDirPath())
            .absoluteFilePath(QStringLiteral("../assets/") + file_name),
    };

    const QString desktop = QStandardPaths::writableLocation(QStandardPaths::DesktopLocation);
    if (!desktop.isEmpty())
    {
        candidates << QDir(desktop).absoluteFilePath(file_name);
    }

    for (const QString &candidate : candidates)
    {
        if (QFileInfo::exists(candidate))
        {
            return QDir::cleanPath(candidate);
        }
    }

    return QString();
}

//------------------------------------------------------------------------------
// Галерея званий машиниста во вкладке «Профиль»: вместо вертикальной лестницы
// с галочками - ряд из трёх фотокарточек погонов (машинист1..3.png) и тонкая
// полоска прогресса разблокировки. Виджеты создаются кодом, .ui не меняется.
//------------------------------------------------------------------------------
void MainWindow::setupProfileTab()
{
    // Подзаголовок «УДОСТОВЕРЕНИЕ МАШИНИСТА» больше не показывается.
    ui->lblProfileCandidateCaption->setVisible(false);

    // Старые метки лестницы карьеры больше не показываются
    ui->lblProfileCareerCaption->setVisible(false);
    ui->lblRankStep0Marker->setVisible(false);
    ui->lblRankStep0Name->setVisible(false);
    ui->lblRankStep0Req->setVisible(false);
    ui->lblRankStep1Marker->setVisible(false);
    ui->lblRankStep1Name->setVisible(false);
    ui->lblRankStep1Req->setVisible(false);
    ui->lblRankStep2Marker->setVisible(false);
    ui->lblRankStep2Name->setVisible(false);
    ui->lblRankStep2Req->setVisible(false);
    ui->lblRankStep3Marker->setVisible(false);
    ui->lblRankStep3Name->setVisible(false);
    ui->lblRankStep3Req->setVisible(false);
    ui->frmRankConnector1->setVisible(false);
    ui->frmRankConnector2->setVisible(false);
    ui->frmRankConnector3->setVisible(false);

    // Верх карточки: строка «Опыт: N EXP» и цель справа, сразу под ней -
    // тонкая полоса прогресса, затем разделитель перед именем курсанта.
    auto *exp_block = new QWidget(ui->profileCandidateCard);
    exp_block->setObjectName(QStringLiteral("profileExpBlock"));
    exp_block->setAttribute(Qt::WA_StyledBackground, true);
    exp_block->setStyleSheet(QStringLiteral(
        "QWidget#profileExpBlock{background-color:transparent;}"));
    auto *exp_layout = new QVBoxLayout(exp_block);
    exp_layout->setContentsMargins(0, 0, 0, 0);
    exp_layout->setSpacing(6);

    auto *exp_header = new QHBoxLayout();
    exp_header->setContentsMargins(0, 0, 0, 0);
    exp_header->setSpacing(8);

    profileExpLabel = new QLabel(tr("Опыт: 0 EXP"), exp_block);
    profileExpLabel->setStyleSheet(QStringLiteral(
        "color:#FFFFFF; font-size:23px; font-weight:bold;"));
    exp_header->addWidget(profileExpLabel, 0, Qt::AlignLeft | Qt::AlignVCenter);
    exp_header->addStretch(1);

    profileExpProgressLabel = new QLabel(exp_block);
    profileExpProgressLabel->setStyleSheet(QStringLiteral(
        "color:#98A2B3; font-size:12px;"));
    profileExpProgressLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    exp_header->addWidget(profileExpProgressLabel, 0,
                          Qt::AlignRight | Qt::AlignVCenter);
    exp_layout->addLayout(exp_header);

    profileExpProgress = new QProgressBar(exp_block);
    profileExpProgress->setRange(0, 100);
    profileExpProgress->setFixedHeight(8);
    profileExpProgress->setTextVisible(false);
    profileExpProgress->setStyleSheet(QStringLiteral(
        "QProgressBar{background-color:#232730; border:0; border-radius:4px;}"
        "QProgressBar::chunk{background-color:#E21A1A; border-radius:4px;}"));
    exp_layout->addWidget(profileExpProgress);

    exp_layout->addSpacing(2);
    auto *exp_separator = new QFrame(exp_block);
    exp_separator->setFixedHeight(1);
    exp_separator->setFrameShape(QFrame::NoFrame);
    exp_separator->setStyleSheet(QStringLiteral(
        "background-color:#262A34; border:0;"));
    exp_layout->addWidget(exp_separator);

    // Заголовок галереи и ряд из трёх карточек-погонов
    auto *gallery = new QWidget(ui->profileCandidateCard);
    gallery->setObjectName(QStringLiteral("rankGallery"));
    gallery->setAttribute(Qt::WA_StyledBackground, true);
    auto *gallery_layout = new QVBoxLayout(gallery);
    gallery_layout->setContentsMargins(0, 0, 0, 0);
    gallery_layout->setSpacing(6);

    gallery->setStyleSheet(QStringLiteral(
        "QWidget#rankGallery{background-color:transparent;}"));

    auto *gallery_caption = new QLabel(tr("ТЕКУЩЕЕ ЗВАНИЕ"), gallery);
    gallery_caption->setObjectName(QStringLiteral("rankGalleryCaption"));
    gallery_caption->setStyleSheet(QStringLiteral(
        "color:#C9D1DC; font-size:16px; font-weight:bold; letter-spacing:1px;"));
    gallery_layout->addWidget(gallery_caption);

    auto *cards_row = new QHBoxLayout();
    cards_row->setSpacing(12);

    // Названия и условия совпадают с РАНГИ instructor.py
    static const char *const names[3] = {
        "Машинист 3 класса", "Машинист 2 класса", "Машинист 1 класса" };
    static const char *const conditions[3] = {"500 EXP", "1 500 EXP", "3 000 EXP"};

    const QString rank_card_closed = QStringLiteral(
        "QFrame[rankCard=\"true\"]{background-color:#161920;"
        " border:1px solid #323948; border-radius:10px;}");
    for (int i = 0; i < 3; ++i)
    {
        // Карточка звания: нейтральная рамка у закрытого звания, красный
        // акцент только у открытого/активного (обновляется в paintProfileCareer).
        auto *rank_card = new QFrame(gallery);
        rank_card->setProperty("rankCard", true);
        rank_card->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
        rank_card->setMinimumWidth(0);
        rank_card->setMaximumWidth(QWIDGETSIZE_MAX);
        rank_card->setStyleSheet(rank_card_closed);
        rankCards[i] = rank_card;

        auto *column = new QVBoxLayout(rank_card);
        column->setContentsMargins(4, 4, 4, 4);
        column->setSpacing(0);

        // Погон заполняет внутреннюю область рамки; текст появляется только
        // на временном оверлее при наведении.
        rankPhotos[i] = new RankPhotoCard(i, rank_card);
        rankPhotos[i]->setPhoto(rankPhotoPath(i + 1).isEmpty() ? QPixmap()
                                                               : QPixmap(rankPhotoPath(i + 1)));
        rankPhotos[i]->setToolTip(QString::fromUtf8(names[i]));
        rankPhotos[i]->setCursor(Qt::PointingHandCursor);
        column->addWidget(rankPhotos[i], 1);

        auto *overlay = new QWidget(rankPhotos[i]);
        overlay->setObjectName(QStringLiteral("rankHoverOverlay"));
        overlay->setAttribute(Qt::WA_StyledBackground, true);
        overlay->setStyleSheet(QStringLiteral(
            "QWidget#rankHoverOverlay{background-color:rgba(14,16,21,0.88);"
            "border-radius:8px;}"));
        auto *overlay_layout = new QVBoxLayout(overlay);
        overlay_layout->setContentsMargins(8, 6, 8, 6);
        overlay_layout->setSpacing(4);

        rankNames[i] = new QLabel(QString::fromUtf8(names[i]), overlay);
        rankNames[i]->setAlignment(Qt::AlignCenter);
        rankNames[i]->setWordWrap(true);
        rankNames[i]->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
        rankNames[i]->setStyleSheet(QStringLiteral(
            "color:#FFFFFF; font-size:14px; font-weight:600; background:transparent;"));
        overlay_layout->addWidget(rankNames[i], 1);

        auto *condition = new QLabel(QString::fromUtf8(conditions[i]), overlay);
        condition->setAlignment(Qt::AlignCenter);
        condition->setWordWrap(true);
        condition->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
        condition->setStyleSheet(QStringLiteral(
            "color:#B8C0CC; font-size:12px; background:transparent;"));
        overlay_layout->addWidget(condition);

        rankStates[i] = new QLabel(tr("ЗАКРЫТО"), overlay);
        rankStates[i]->setAlignment(Qt::AlignCenter);
        rankStates[i]->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
        rankStates[i]->setStyleSheet(QStringLiteral(
            "color:#8A94A3; font-size:12px; font-weight:bold; background:transparent;"));
        overlay_layout->addWidget(rankStates[i]);
        overlay->setGeometry(rankPhotos[i]->rect());
        overlay->hide();
        overlay->setAttribute(Qt::WA_TransparentForMouseEvents, true);
        rankPhotos[i]->installEventFilter(this);
        rankPhotos[i]->setProperty("rankHoverOverlay", QVariant::fromValue<QObject *>(overlay));

        cards_row->addWidget(rank_card, 1);
        cards_row->setStretch(i, 1);
    }
    gallery_layout->addLayout(cards_row);

    // Под погонами - одна трёхсегментная полоска прогресса: сегменты рисует
    // сам QProgressBar (QProgressBar::chunk), отдельные отметки не нужны

    // Полоска прогресса разблокировки званий
    rankProgress = new QProgressBar(gallery);
    rankProgress->setFixedHeight(8);
    rankProgress->setTextVisible(false);
    rankProgress->setRange(0, 100);
    rankProgress->setValue(0);
    // До первого пересчёта прогресс нулевой: только тёмно-серый фон.
    // Тонкие разделители на три сегмента рисует paintEvent полоски.
    rankProgress->setStyleSheet(QStringLiteral(
        "QProgressBar{background-color:#232730; border:0; border-radius:4px;}"
        "QProgressBar::chunk{background-color:transparent; border-radius:0px;}"));
    // Разделители сегментов рисуем поверх полоски после стандартной отрисовки
    rankProgress->installEventFilter(this);
    gallery_layout->addWidget(rankProgress);


    // Галерея встаёт сразу после блока звания, над скрытой лестницей;
    // блок опыта - первым сверху, с плотным шагом 12 px между секциями.
    auto *candidate_layout = qobject_cast<QVBoxLayout *>(ui->profileCandidateCard->layout());
    if (candidate_layout != nullptr)
    {
        candidate_layout->setSpacing(6);
        candidate_layout->insertWidget(0, exp_block);
        // После вставки блока опыта строка звания сдвинулась на позицию 2
        candidate_layout->insertWidget(3, gallery);
    }

    // Квадратный значок слева от Имени и Фамилии не показывается:
    // шапка удостоверения выравнивается по левому краю карточки
    ui->lblRankEmblem->setVisible(false);

    // Карандаш ✎ рядом с Именем и Фамилией в шапке удостоверения
    setupRankNameEdit();
    setupVkLink();
}

//------------------------------------------------------------------------------
// Полоска прогресса званий: обычная отрисовка QProgressBar (тёмно-серый фон
// и красное заполнение), затем две тонкие вертикальные риски на 33.3% и 66.6%,
// делящие её на три сегмента - по одной ступени на сегмент.
//------------------------------------------------------------------------------
void MainWindow::paintRankProgressBar()
{
    if (rankProgress == nullptr)
    {
        return;
    }

    // Стандартная отрисовка полоски (фон, заполнение по value)
    QStylePainter painter(rankProgress);
    QStyleOptionProgressBar option;
    option.initFrom(rankProgress);
    option.minimum = rankProgress->minimum();
    option.maximum = rankProgress->maximum();
    option.progress = rankProgress->value();
    option.text = rankProgress->text();
    option.textVisible = false;
    option.textAlignment = Qt::AlignCenter;
    painter.drawControl(QStyle::CE_ProgressBar, option);

    // Тонкие разделители сегментов: цвет фона галереи (#161A20)
    painter.setRenderHint(QPainter::Antialiasing, false);
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(QStringLiteral("#161A20")));

    const int h = rankProgress->height();
    const int w = rankProgress->width();
    for (int seg = 1; seg < 3; ++seg)
    {
        const int x = qRound(w * seg / 3.0);
        painter.drawRect(QRectF(x - 1.0, 1.0, 2.0, h - 2.0));
    }
}

//------------------------------------------------------------------------------
// Карандаш ✎ рядом с Именем и Фамилией: открывает окно ввода имени.
// Виджет создаётся кодом и ставится справа от заголовка в шапке удостоверения.
//------------------------------------------------------------------------------
void MainWindow::setupRankNameEdit()
{
    if (rankNameEdit != nullptr)
    {
        return;
    }

    QWidget *title = ui->lblProfileRank->parentWidget();
    auto *title_layout = title != nullptr ? qobject_cast<QHBoxLayout *>(title->layout())
                                          : nullptr;
    if (title_layout == nullptr)
    {
        return;
    }

    rankNameEdit = new QToolButton(title);
    rankNameEdit->setText(QStringLiteral("✎"));
    rankNameEdit->setCursor(Qt::PointingHandCursor);
    rankNameEdit->setFixedSize(22, 22);
    rankNameEdit->setToolTip(tr("Изменить Имя и Фамилию"));
    rankNameEdit->setFocusPolicy(Qt::NoFocus);
    rankNameEdit->setStyleSheet(QStringLiteral(
        "QToolButton{color:#98A2B3; background-color:transparent; border:0;"
        " font-size:14px;}"
        "QToolButton:hover{color:#E2231A;}"));
    connect(rankNameEdit, &QToolButton::clicked, this, &MainWindow::editProfileDriverName);

    title_layout->addWidget(rankNameEdit, 0, Qt::AlignVCenter);
}

QString MainWindow::vkLinkStatePath() const
{
    return instructorAIDir() + QStringLiteral("/vk_link_state.json");
}

static QString vkTokenFilePath(const QString &ai_dir)
{
    const QString override_path = qEnvironmentVariable("VK_TOKEN_FILE").trimmed();
    if (!override_path.isEmpty())
        return override_path;
    const QString appdata = qEnvironmentVariable("APPDATA").trimmed();
    if (!appdata.isEmpty())
        return QDir(appdata).filePath(QStringLiteral("MAGISTRAL/vk_token.txt"));
    return QDir(ai_dir).filePath(QStringLiteral("vk_token.txt"));
}

void MainWindow::ensureVkBotStarted()
{
    if (vkBotAutoStartTried)
        return;

    QJsonObject state;
    if (!readVkLinkState(state))
        return;
    if (!state.value(QStringLiteral("linked")).toBool(false))
        return;

    const QString ai = instructorAIDir();
    const QString token_path = vkTokenFilePath(ai);
    if (token_path.isEmpty() || !QFileInfo(token_path).isFile())
        return;

    vkBotAutoStartTried = true;
    startVkBot();
}

bool MainWindow::readVkLinkState(QJsonObject &state) const
{
    QFile file(vkLinkStatePath());
    if (!file.open(QIODevice::ReadOnly)) return false;
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
    if (!doc.isObject()) return false;
    state = doc.object();
    return true;
}

bool MainWindow::writeVkLinkState(const QJsonObject &state) const
{
    QSaveFile file(vkLinkStatePath());
    if (!file.open(QIODevice::WriteOnly)) return false;
    file.write(QJsonDocument(state).toJson(QJsonDocument::Indented));
    return file.commit();
}

bool MainWindow::startVkBot() const
{
    const QString ai = instructorAIDir();
    const QString script = ai + QStringLiteral("/vk_bot.py");
    if (!QFileInfo::exists(script)) return false;
    QString python = radioPythonExecutable();
#ifdef Q_OS_WIN
    if (python.endsWith(QStringLiteral("python.exe"), Qt::CaseInsensitive))
    {
        const QString pythonw = python.left(python.size() - 10) + QStringLiteral("pythonw.exe");
        if (QFileInfo::exists(pythonw)) python = pythonw;
    }
#endif
    const QString launch_log_path = ai + QStringLiteral("/vk_bot_launcher.log");
    if (QFileInfo(launch_log_path).size() > 2 * 1024 * 1024)
    {
        QFile::remove(launch_log_path + QStringLiteral(".1"));
        QFile::rename(launch_log_path, launch_log_path + QStringLiteral(".1"));
    }
    QFile launch_log(launch_log_path);
    if (launch_log.open(QIODevice::WriteOnly | QIODevice::Append))
    {
        launch_log.write(QStringLiteral("%1 launcher: start python=%2 script=%3\n")
                         .arg(QDateTime::currentDateTime().toString(Qt::ISODate), python, script)
                         .toUtf8());
        launch_log.close();
    }
    qint64 pid = 0;
    QProcess process;
    configureQuietProcess(process);
    process.setProgram(python);
    process.setArguments(QStringList() << QStringLiteral("-u") << script);
    process.setWorkingDirectory(ai);
    const bool started = process.startDetached(&pid);
    if (launch_log.open(QIODevice::WriteOnly | QIODevice::Append))
    {
        launch_log.write(QStringLiteral("%1 launcher: start result=%2 pid=%3\n")
                         .arg(QDateTime::currentDateTime().toString(Qt::ISODate))
                         .arg(started ? QStringLiteral("ok") : QStringLiteral("failed"))
                         .arg(pid).toUtf8());
        launch_log.close();
    }
    return started;
}

void MainWindow::setupVkLink()
{
    if (vkLinkWidget != nullptr) return;
    QWidget *parent = ui->profileCandidateCard;
    auto *layout = ui->profileRankRow;
    if (layout == nullptr) return;

    // Имя занимает место слева, stretch отделяет его от кнопки ВК справа:
    // кнопка всегда остаётся у правого внутреннего края карточки.
    ui->lblProfileRank->setWordWrap(false);
    ui->lblProfileRank->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
    vkLinkWidget = new QWidget(parent);
    vkLinkWidget->setObjectName(QStringLiteral("vkProfileLoginButton"));
    vkLinkWidget->setAttribute(Qt::WA_StyledBackground, true);
    vkLinkWidget->setStyleSheet(QStringLiteral(
        "QWidget#vkProfileLoginButton{background-color:transparent;}"));
    auto *box = new QHBoxLayout(vkLinkWidget);
    box->setContentsMargins(4, 0, 0, 0);
    box->setSpacing(0);
    vkLinkButton = new QPushButton(tr("Войти через ВК"), vkLinkWidget);
    vkLinkButton->setVisible(true);
    vkLinkWidget->setVisible(true);
    vkLinkButton->setCursor(Qt::PointingHandCursor);
    vkLinkButton->setFixedHeight(36);
    vkLinkButton->setMinimumWidth(145);
    vkLinkButton->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    box->addWidget(vkLinkButton);
    layout->addStretch(1);
    layout->addWidget(vkLinkWidget, 0, Qt::AlignRight | Qt::AlignVCenter);
    connect(vkLinkButton, &QPushButton::clicked, this, [this]()
    {
        QJsonObject state;
        readVkLinkState(state);
        if (isVkLinked(state))
            unlinkVkProfile();
        else
        {
            startupAuthActive = true;
            setupStartupAuth();
        }
    });
    connect(&vkLinkTimer, &QTimer::timeout, this, &MainWindow::syncVkLinkState);
    vkLinkTimer.start(1500);
    syncVkLinkState();
}

void MainWindow::refreshVkLink()
{
    if (vkLinkButton == nullptr) return;
    QJsonObject state;
    readVkLinkState(state);
    const qint64 id = static_cast<qint64>(state.value("linked_vk_id").toDouble(0));
    if (isVkLinked(state))
    {
        const QString name = state.value("vk_name").toString();
        vkLinkButton->setText(tr("Выйти из ВК"));
        vkLinkButton->setToolTip(QStringLiteral("Аккаунт ВКонтакте привязан: @id%1").arg(id));
        vkLinkButton->setStyleSheet(QStringLiteral(
            "QPushButton{color:#FFFFFF;background-color:#1E222B;border:1px solid #2F3542;"
            "border-radius:8px;padding:8px 18px;font-size:13px;font-weight:600;outline:none;}"
            "QPushButton:hover{background-color:#262B36;border:1px solid #404859;}"
            "QPushButton:pressed{background-color:#181B22;}"
            "QPushButton:focus{outline:none;}"));
        if (vkObservedLink != QString::number(id) + name)
        {
            vkObservedLink = QString::number(id) + name;
            refreshProfile();
        }
    }
    else if (state.value("code").toString().startsWith(QStringLiteral("MAG-")))
    {
        vkLinkButton->setText(tr("Войти через ВК"));
        vkLinkButton->setToolTip(tr("Отправьте код %1 боту").arg(state.value("code").toString()));
        vkLinkButton->setStyleSheet(QStringLiteral(
            "QPushButton{color:#FFFFFF;background-color:#1E222B;border:1px solid #2F3542;"
            "border-radius:8px;padding:8px 18px;font-size:13px;font-weight:600;outline:none;}"
            "QPushButton:hover{background-color:#262B36;border:1px solid #404859;}"
            "QPushButton:pressed{background-color:#181B22;}"
            "QPushButton:focus{outline:none;}"));
    }
    else
    {
        vkLinkButton->setText(tr("Войти через ВК"));
        vkLinkButton->setToolTip(QString());
        vkLinkButton->setStyleSheet(QStringLiteral(
            "QPushButton{color:#FFFFFF;background-color:#1E222B;border:1px solid #2F3542;"
            "border-radius:8px;padding:8px 18px;font-size:13px;font-weight:600;outline:none;}"
            "QPushButton:hover{background-color:#262B36;border:1px solid #404859;}"
            "QPushButton:pressed{background-color:#181B22;}"
            "QPushButton:focus{outline:none;}"));
    }
}

void MainWindow::syncVkLinkState()
{
    QJsonObject state;
    if (!readVkLinkState(state)) return;

    const bool linked = isVkLinked(state);
    const bool changed = vkLastLinkedKnown && linked != vkLastLinked;
    vkLastLinked = linked;
    vkLastLinkedKnown = true;
    ensureVkBotStarted();

    if (linked)
    {
        // Подтверждение кода могло прийти из VK-чата, пока оверлей был открыт.
        startupAuthActive = false;
        if (authOverlay != nullptr)
        {
            authOverlay->hide();
            authOverlay->close();
        }
        refreshVkLink();
        refreshProfile();
        return;
    }

    refreshVkLink();
    if (changed)
    {
        // Отвязка из VK-чата должна вернуть пользователя к гостевой авторизации.
        unlinkVkProfile();
    }
}

void MainWindow::startVkBotAndCreateCode()
{
    QJsonObject state;
    readVkLinkState(state);
    // Шестизначный буквенно-цифровой код (36^6 вариантов) со сроком действия
    // 10 минут: подбор кода MAG-XXXX стал практически невозможен.
    static const QString alphabet = QStringLiteral("ABCDEFGHJKLMNPQRSTUVWXYZ23456789");
    QString suffix;
    for (int i = 0; i < 6; ++i)
        suffix.append(alphabet.at(QRandomGenerator::global()->bounded(alphabet.size())));
    const QString code = QStringLiteral("MAG-") + suffix;
    state.insert(QStringLiteral("code"), code);
    state.insert(QStringLiteral("expires_at"),
                 static_cast<double>(QDateTime::currentSecsSinceEpoch() + 600));
    state.insert(QStringLiteral("linked"), false);
    state.remove(QStringLiteral("linked_vk_id"));
    state.remove(QStringLiteral("vk_name"));
    state.remove(QStringLiteral("pending_code"));
    writeVkLinkState(state);
    if (startVkBot())
        vkBotAutoStartTried = true;
    refreshVkLink();
    QDesktopServices::openUrl(QUrl(QStringLiteral("https://vk.me/magistral_project")));
}

void MainWindow::unlinkVkProfile()
{
    QJsonObject state;
    readVkLinkState(state);
    state.remove(QStringLiteral("linked_vk_id"));
    state.remove(QStringLiteral("vk_name"));
    state.remove(QStringLiteral("code"));
    state.remove(QStringLiteral("pending_code"));
    state.remove(QStringLiteral("last_notified_trip_id"));
    state.remove(QStringLiteral("last_trip_id"));
    state.remove(QStringLiteral("last_trip_timestamp"));
    state.insert(QStringLiteral("linked"), false);
    state.insert(QStringLiteral("driver_name"), QStringLiteral("Иван Петров"));
    writeVkLinkState(state);
    // После выхода профиль возвращается к локальному гостевому имени.
    const QString history_path = instructorAIDir() + QStringLiteral("/profile_history.json");
    QJsonObject history;
    QFile history_file(history_path);
    if (history_file.open(QIODevice::ReadOnly))
    {
        const QJsonDocument doc = QJsonDocument::fromJson(history_file.readAll());
        if (doc.isObject()) history = doc.object();
    }
    history.insert(QStringLiteral("driver_name"), QStringLiteral("Иван Петров"));
    QSaveFile history_out(history_path);
    if (history_out.open(QIODevice::WriteOnly))
    {
        history_out.write(QJsonDocument(history).toJson(QJsonDocument::Indented));
        history_out.commit();
    }
    QSettings settings(QSettings::IniFormat, QSettings::UserScope,
                       QStringLiteral("MAGISTRAL"), QStringLiteral("Launcher"));
    settings.setValue(QStringLiteral("profile/driver_name"), QStringLiteral("Иван Петров"));
    vkObservedLink.clear();
    refreshVkLink();
    refreshProfile();
    startupAuthActive = true;
    setupStartupAuth();
}

bool MainWindow::isVkLinked(const QJsonObject &state) const
{
    // Авторизация подтверждена только при явном флаге/ID ВК, а имя профиля
    // не пустое и не «Гость» (либо есть токен).
    const bool flag = state.contains(QStringLiteral("linked"))
                          ? state.value(QStringLiteral("linked")).toBool(false)
                          : state.value(QStringLiteral("linked_vk_id")).toVariant().toLongLong() > 0;
    if (!flag)
        return false;

    const QString name = state.value(QStringLiteral("vk_name")).toString().trimmed();
    const QString token = state.value(QStringLiteral("token")).toString().trimmed();
    const bool name_ok = !name.isEmpty()
        && name.compare(QStringLiteral("Гость"), Qt::CaseInsensitive) != 0;
    const bool saved_vk_id = state.value(QStringLiteral("linked_vk_id"))
                                     .toVariant().toLongLong() > 0
                          || state.value(QStringLiteral("vk_id"))
                                     .toVariant().toLongLong() > 0;
    return name_ok || !token.isEmpty() || saved_vk_id;
}

void MainWindow::setupStartupAuth()
{
    QJsonObject state;
    readVkLinkState(state);
    if (isVkLinked(state))
    {
        startupAuthActive = false;
        if (authOverlay != nullptr)
        {
            authOverlay->hide();
            authOverlay->close();
        }
        return;
    }
    if (authOverlay == nullptr)
        startupAuthActive = true;
    if (!startupAuthActive) return;
    if (authOverlay != nullptr)
    {
        authOverlay->show();
        authOverlay->raise();
        return;
    }

    authOverlay = new QWidget(this);
    authOverlay->setObjectName(QStringLiteral("startupAuthOverlay"));
    authOverlay->setWindowFlags(Qt::Widget | Qt::FramelessWindowHint);
    authOverlay->setAttribute(Qt::WA_StyledBackground, true);
    authOverlay->setStyleSheet(QStringLiteral(R"(
        QWidget#startupAuthOverlay { background:rgba(9,10,13,212); }
        QFrame#authCard { background:#18191D; border:1px solid #26282F; border-radius:16px; }
        QFrame#authCard QLabel { background:transparent; border:none; padding:0; }
        QLabel#authHeading { color:#F3F4F6; font-size:24px; font-weight:700; }
        QLabel#authText { color:#9CA3AF; font-size:13px; }
        QLabel#authCode { color:#F3F4F6; font-size:30px; font-weight:700; letter-spacing:4px; }
        QFrame#authCard QPushButton {
            padding:0; border-radius:10px; font-size:14px;
            color:#E5E7EB; background:#22252C; border:1px solid #323640;
            min-height:42px; max-height:42px;
        }
        QFrame#authCard QPushButton:hover { background:#2A2E37; }
        QFrame#authCard QPushButton:pressed { background:#1C1F25; }
        QFrame#authCard QPushButton#authVk {
            background:#E21A1A; color:#FFFFFF; font-weight:700;
            border:none; min-height:44px; max-height:44px;
        }
        QFrame#authCard QPushButton#authVk:hover { background:#C81414; }
        QFrame#authCard QPushButton#authVk:pressed { background:#A61010; }
    )"));

    auto *root = new QVBoxLayout(authOverlay);
    root->setContentsMargins(24, 24, 24, 24);
    auto *card = new QFrame(authOverlay);
    card->setObjectName(QStringLiteral("authCard"));
    card->setFixedWidth(456);
    auto *box = new QVBoxLayout(card);
    box->setContentsMargins(36, 32, 36, 32);
    box->setSpacing(10);

    auto *logo = new QLabel(card);
    logo->setObjectName(QStringLiteral("authLogo"));
    logo->setAlignment(Qt::AlignCenter);
    const QPixmap source(QStringLiteral(":/images/logo_magistral_wide.png"));
    const qreal ratio = logo->devicePixelRatioF();
    QPixmap scaled = source.scaledToWidth(qRound(272 * ratio), Qt::SmoothTransformation);
    scaled.setDevicePixelRatio(ratio);
    logo->setPixmap(scaled);

    authTitle = new QLabel(tr("Авторизация курсанта"), card);
    authTitle->setObjectName(QStringLiteral("authHeading"));
    authTitle->setAlignment(Qt::AlignCenter);
    authMessage = new QLabel(card);
    authMessage->hide();
    authMessage->setObjectName(QStringLiteral("authText"));
    authMessage->setWordWrap(true);
    authMessage->setAlignment(Qt::AlignCenter);
    authCode = new QLabel(card);
    authCode->setObjectName(QStringLiteral("authCode"));
    authCode->setAlignment(Qt::AlignCenter);
    authCode->setVisible(false);
    authVkButton = new QPushButton(QStringLiteral("Войти через ВКонтакте"), card);
    authVkButton->setObjectName(QStringLiteral("authVk"));
    authVkButton->setCursor(Qt::PointingHandCursor);
    authCopyButton = new QPushButton(QStringLiteral("Скопировать код"), card);
    authCopyButton->setObjectName(QStringLiteral("authCopy"));
    authCopyButton->setVisible(false);
    authOfflineButton = new QPushButton(QStringLiteral("Продолжить офлайн (Гостевой режим)"), card);
    authOfflineButton->setObjectName(QStringLiteral("authOffline"));
    authOfflineButton->setCursor(Qt::PointingHandCursor);
    authCopyButton->setCursor(Qt::PointingHandCursor);
    box->addWidget(logo, 0, Qt::AlignHCenter);
    box->addSpacing(12);
    box->addWidget(authTitle);
    box->addWidget(authMessage);
    box->addSpacing(12);
    box->addWidget(authCode);
    box->addWidget(authVkButton);
    box->addWidget(authCopyButton);
    box->addWidget(authOfflineButton);
    root->addWidget(card, 0, Qt::AlignCenter);

    connect(authVkButton, &QPushButton::clicked, this, [this]()
    {
        startVkBotAndCreateCode();
        QJsonObject state;
        readVkLinkState(state);
        authCode->setText(state.value(QStringLiteral("code")).toString());
        authCode->setVisible(true);
        authCopyButton->setVisible(true);
        authMessage->setText(QStringLiteral("Отправьте этот код боту в ВК. Ожидание подтверждения…"));
        authMessage->show();
        authVkButton->setText(QStringLiteral("Открыть диалог VK"));
    });
    connect(authCopyButton, &QPushButton::clicked, this, [this]()
    {
        QApplication::clipboard()->setText(authCode->text());
        authCopyButton->setText(QStringLiteral("Код скопирован"));
    });
    connect(authOfflineButton, &QPushButton::clicked, this, [this]()
    {
        QJsonObject state;
        readVkLinkState(state);
        state.insert(QStringLiteral("linked"), false);
        state.remove(QStringLiteral("code"));
        state.remove(QStringLiteral("expires_at"));
        state.remove(QStringLiteral("pending_code"));
        writeVkLinkState(state);
        startupAuthActive = false;
        if (authOverlay != nullptr) authOverlay->close();
        refreshProfile();
    });
    authOverlay->setGeometry(rect());
    startupAuthActive = true;
    authOverlay->show();
    authOverlay->raise();
    refreshStartupAuth();
}

void MainWindow::refreshStartupAuth()
{
    if (authOverlay == nullptr) return;
    QJsonObject state;
    readVkLinkState(state);
    if (isVkLinked(state))
    {
        startupAuthActive = false;
        authOverlay->close();
        refreshProfile();
        return;
    }
    authOverlay->setGeometry(rect());
    authOverlay->raise();
    QTimer::singleShot(1000, this, &MainWindow::refreshStartupAuth);
}

//------------------------------------------------------------------------------
// Фотокарточка звания: строгий прямоугольник без скругления углов.
// Фото погона всегда в оригинальном цвете; отличие только в рамке - серая у
// закрытого звания, красная #E2231A у открытого.
//------------------------------------------------------------------------------
RankPhotoCard::RankPhotoCard(const int index, QWidget *parent)
    : QWidget(parent), index(index)
{
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    setMinimumHeight(96);
    setCursor(Qt::PointingHandCursor);
    // Карточка прозрачна: фон и рамку рисует QFrame-контейнер звания.
    setAttribute(Qt::WA_TranslucentBackground, true);
    setAutoFillBackground(false);
}

void RankPhotoCard::setPhoto(const QPixmap &p)
{
    photo = p;
    update();
}

void RankPhotoCard::setUnlocked(const bool value)
{
    if (unlocked != value)
    {
        unlocked = value;
        update();
    }
}

bool RankPhotoCard::isUnlocked() const
{
    return unlocked;
}

QSize RankPhotoCard::sizeHint() const
{
    return QSize(120, 120);
}

void RankPhotoCard::mouseReleaseEvent(QMouseEvent *event)
{
    QWidget::mouseReleaseEvent(event);
}

void RankPhotoCard::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);

    const QRectF inner = QRectF(rect()).adjusted(1.0, 1.0, -1.0, -1.0);

    // Скруглённое фото погона внутри карточки звания
    QPainterPath clip;
    clip.addRoundedRect(inner, 6.0, 6.0);
    painter.setClipPath(clip);
    if (!photo.isNull())
    {
        // Срезаем внешнюю красную кромку исходного PNG: рамку карточки
        // задаёт контейнер (серая у закрытых, красная у открытых званий).
        const int crop_x = qMax(1, photo.width() / 48);
        const int crop_y = qMax(1, photo.height() / 38);
        const QRect src(crop_x, crop_y,
                        qMax(1, photo.width() - 2 * crop_x),
                        qMax(1, photo.height() - 2 * crop_y));
        const QPixmap cropped = photo.copy(src);
        const QPixmap shown = cropped.scaled(inner.size().toSize(),
                                             Qt::KeepAspectRatioByExpanding,
                                             Qt::SmoothTransformation);
        const qreal source_y = qMax(0.0,
            (shown.height() - inner.height()) / 2.0 - 17.0);
        const QRectF source((shown.width() - inner.width()) / 2.0,
                            source_y,
                            inner.width(), inner.height());
        painter.drawPixmap(inner, shown, source);
    }
    else
    {
        // Нет файла - нейтральная заглушка со звездой
        QFont star_font = font();
        star_font.setPointSizeF(22.0);
        star_font.setBold(true);
        painter.setFont(star_font);
        painter.setPen(QColor(unlocked ? QStringLiteral("#E2231A")
                                       : QStringLiteral("#3A414C")));
        painter.drawText(inner, Qt::AlignCenter, QStringLiteral("★"));
    }

    // Закрытое звание не затемняется и не обесцвечивается: фото в оригинале
    painter.setClipping(false);

}
//------------------------------------------------------------------------------
// Имя и Фамилия курсанта в шапке удостоверения.
// Источники по старшинству: driver_name из profile_history.json (его пишут и
// лаунчер, и instructor.py), затем QSettings (переживает перезапись журнала),
// затем Иван Петров. Инициалы для значка без класса: «ИП».
//------------------------------------------------------------------------------
QString MainWindow::profileDriverName() const
{
    const QString default_name = tr("Иван Петров");

    const QString history_path = instructorAIDir() + QStringLiteral("/profile_history.json");
    QFile f(history_path);
    if (f.open(QIODevice::ReadOnly))
    {
        const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
        f.close();
        const QString saved = doc.object().value("driver_name").toString().trimmed();
        if (!saved.isEmpty())
        {
            return saved;
        }
    }

    QSettings settings(QSettings::IniFormat, QSettings::UserScope,
                       QStringLiteral("MAGISTRAL"), QStringLiteral("Launcher"));
    const QString stored = settings.value(QStringLiteral("profile/driver_name"))
                               .toString().trimmed();
    return stored.isEmpty() ? default_name : stored;
}

//------------------------------------------------------------------------------
// Окно ввода Имени и Фамилии. Сохраняем в profile_history.json (driver_name,
// остальные поля журнала не трогаем) и дублируем в QSettings. Если инструктор
// в этот момент пишет журнал - повторяем запись после его завершения.
//------------------------------------------------------------------------------
void MainWindow::editProfileDriverName()
{
    bool ok = false;
    const QString current = profileDriverName();
    const QString entered = QInputDialog::getText(this, tr("Имя и Фамилия"),
                                                  tr("Введите Имя и Фамилию:"),
                                                  QLineEdit::Normal, current, &ok);
    if (!ok)
    {
        return;
    }

    const QString name = entered.simplified();
    if (name.isEmpty())
    {
        return;
    }

    // Резервная копия: instructor.py при следующем разборе сохранит её в журнал
    QSettings settings(QSettings::IniFormat, QSettings::UserScope,
                       QStringLiteral("MAGISTRAL"), QStringLiteral("Launcher"));
    settings.setValue(QStringLiteral("profile/driver_name"), name);

    if (instructorPending)
    {
        // Фоновый разбор рейса перезапишет журнал целиком - отложим запись
        pendingDriverName = name;
        paintProfileHeader();
        return;
    }

    const QString history_path = instructorAIDir() + QStringLiteral("/profile_history.json");

    QJsonObject history;
    QFile f(history_path);
    if (f.open(QIODevice::ReadOnly))
    {
        const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
        f.close();
        if (doc.isObject())
        {
            history = doc.object();
        }
    }

    history.insert(QStringLiteral("driver_name"), name);

    QSaveFile out(history_path);
    if (out.open(QIODevice::WriteOnly))
    {
        out.write(QJsonDocument(history).toJson(QJsonDocument::Indented));
        out.commit();
    }

    paintProfileHeader();
}

//------------------------------------------------------------------------------
// Значок и строка «Текущее звание: ...» в шапке удостоверения.
// Текущее звание определяют разблокированные погоны (как в галерее), а не
// поле rank журнала - так значок и строка всегда совпадают с прогрессом.
//------------------------------------------------------------------------------
int MainWindow::profileRankLevel() const
{
    const int exp = qMax(0, profileHistory.value("exp").toInt(0));
    return exp >= 3000 ? 3 : exp >= 1500 ? 2 : exp >= 500 ? 1 : 0;
}

void MainWindow::paintProfileHeader()
{
    const QString name = profileDriverName();
    ui->lblProfileRank->setText(name);

    const int level = profileRankLevel();

    static const char *const ranks[4] = {
        "Машинист без класса", "Машинист 3 класса", "Машинист 2 класса",
        "Машинист 1 класса" };

    // Квадратный значок с инициалами слева больше не нужен: Имя и Фамилия
    // и строка «Текущее звание» выравниваются по левому краю карточки.
    // Виджет скрыт, его текст не обновляется.
    ui->lblRankEmblem->setVisible(false);

    ui->lblProfileRankRole->hide();
    if (auto *gallery_caption = ui->tab_profile->findChild<QLabel *>(
            QStringLiteral("rankGalleryCaption")))
    {
        gallery_caption->setText(
            tr("ТЕКУЩЕЕ ЗВАНИЕ: %1")
                .arg(QString::fromUtf8(ranks[level]).toUpper()));
    }

    const int exp = qMax(0, profileHistory.value("exp").toInt(0));
    if (profileExpProgressLabel && profileExpProgress)
    {
        profileExpProgressLabel->hide();
        static const int thresholds[] = {500, 1500, 3000};
        static const char *const titles[] = {"Машиниста 3 класса", "Машиниста 2 класса", "Машиниста 1 класса"};
        if (level >= 3) {
            if (profileExpLabel) profileExpLabel->setText(tr("Максимальное звание достигнуто"));
            profileExpProgress->setValue(100);
        } else {
            const int start = level == 0 ? 0 : thresholds[level-1];
            const int goal = thresholds[level];
            if (profileExpLabel) profileExpLabel->setText(tr("%1 / %2 EXP до %3")
                .arg(QLocale().toString(exp-start)).arg(QLocale().toString(goal-start))
                .arg(QString::fromUtf8(titles[level])));
            profileExpProgress->setValue(qBound(0, (exp-start)*100/(goal-start), 100));
        }
    }
}


//------------------------------------------------------------------------------
// Вкладка «Профиль»: карточка курсанта, последний протокол ИИ-инструктора и
// журнал поездок. Источник данных - deploy\ai\profile_history.json, который
// переписывает instructor.py (ранг, накат, средний балл, протоколы рейсов).
//------------------------------------------------------------------------------
static QString jsonToText(const QJsonValue &v)
{
    if (v.isString())
    {
        return v.toString();
    }
    if (v.isDouble())
    {
        return QString::number(v.toDouble());
    }
    return QString();
}

void MainWindow::refreshProfile()
{
    // Разбор инструктора уже идёт: не перечитываем наполовину записанный журнал
    if (instructorPending)
    {
        return;
    }

    const QString history_path = instructorAIDir() + QStringLiteral("/profile_history.json");

    QJsonObject history;
    QFile f(history_path);
    if (f.open(QIODevice::ReadOnly))
    {
        const QByteArray raw = f.readAll();
        f.close();
        const QJsonDocument doc = QJsonDocument::fromJson(raw);
        if (doc.isObject())
        {
            history = doc.object();
        }
    }
    profileHistory = history;
    if (!profileHistory.contains("exp")) profileHistory.insert("exp", 0);
    QJsonArray normalizedTrips = profileHistory.value("trips").toArray();
    for (int i = 0; i < normalizedTrips.size(); ++i)
    {
        QJsonObject trip = normalizedTrips[i].toObject();
        if (!trip.contains("exp_delta"))
        {
            const int grade = trip.value("grade").toInt(1);
            trip.insert("exp_delta", grade == 5 ? 250 : grade == 4 ? 150 : grade == 3 ? 50 : -100);
            normalizedTrips[i] = trip;
        }
    }
    profileHistory.insert("trips", normalizedTrips);

    const int trips_total = history.value("trips_total").toInt(0);

    // --- Шапка удостоверения: Имя и Фамилия, значок, строка текущего звания ---
    paintProfileHeader();

    // --- Индекс текущего звания (эмблема и лестница карьеры) ---
    // Текущее звание определяют разблокированные погоны (как в галерее):
    // Машинист без класса -> 3 класса -> 2 класса -> 1 класса.
    // Так значок и строка «Текущее звание» совпадают с прогрессом.
    const int rank_idx = profileRankLevel();

    // --- Лестница карьеры в карточке курсанта ---
    paintProfileCareer(rank_idx);

    // --- История выездов: карточки-плашки вместо таблицы ---
    // Каждый рейс - горизонтальная карточка с маршрутом, локомотивом,
    // датой, накатом, макс. скоростью и крупным бейджем оценки.
    // Полная запись рейса кладётся в Qt::UserRole - клик открывает протокол.
    QJsonArray trips = history.value("trips").toArray();
    ui->lwProfileJournal->clear();

    int row = 0;
    for (const QJsonValue &value : trips)
    {
        const QJsonObject trip = value.toObject();
        auto *item = new QListWidgetItem(ui->lwProfileJournal);
        item->setData(Qt::UserRole, trip);
        QWidget *trip_card = buildTripCard(trip, row);
        ui->lwProfileJournal->setItemWidget(item, trip_card);
        trip_card->ensurePolished();
        item->setSizeHint(QSize(0, qMax(72, trip_card->sizeHint().height())));
        ++row;
    }

    // Пустая история - карточка-приглашение, а не чёрное поле.
    // Как только появляется рейс - показываем карточки.
    ui->profileJournalStack->setCurrentIndex(trips.isEmpty() ? 1 : 0);
    ui->lblProfileJournalHint->hide();

    // --- KPI-карточки под верхним блоком ---
    int clean_epk = 0;
    for (const QJsonValue &value : trips)
    {
        if (value.toObject().value("epk_trips").toInt(0) == 0)
        {
            ++clean_epk;
        }
    }
    paintProfileKpi(clean_epk, trips_total);
}

//------------------------------------------------------------------------------
// KPI-карточки: крупная белая цифра и подпись на единой тёмно-графитовой
// подложке (#161A20) с тонкой нейтральной рамкой (#262C36).
//------------------------------------------------------------------------------
void MainWindow::paintProfileKpi(const int clean_epk, const int trips_total)
{
    struct Kpi
    {
        QFrame *frame;
        QLabel *caption;
        QLabel *value;
        QString title;
        QString text;
        QString tooltip;
    };

    const bool has_trips = trips_total > 0;
    const Kpi kpis[] = {
        { ui->frmProfileKpi1, ui->lblProfileKpiCaptionDistance, ui->lblProfileKpiValueDistance,
          tr("НАКОПЛЕНО ОПЫТА, EXP"),
          QString::number(qMax(0, profileHistory.value("exp").toInt(0))),
          tr("Опыт, накопленный по итогам оценок рейсов") },
        { ui->frmProfileKpi2, ui->lblProfileKpiCaptionTrips, ui->lblProfileKpiValueTrips,
          tr("ЗАВЕРШЕНО РЕЙСОВ"),
          QString::number(trips_total),
          tr("Рейсы, разобранные локальным ИИ-инструктором") },
        { ui->frmProfileKpi3, ui->lblProfileKpiCaptionGrade, ui->lblProfileKpiValueGrade,
          tr("СРЕДНИЙ БАЛЛ ИИ"),
          has_trips ? QString::number(profileHistory.value("avg_grade").toDouble(0.0), 'f', 2)
                    : QStringLiteral("—"),
          tr("Средняя оценка ИИ-инструктора по журналу рейсов") },
        { ui->frmProfileKpi4, ui->lblProfileKpiCaptionEpk, ui->lblProfileKpiValueEpk,
          tr("РЕЙСОВ БЕЗ СРЫВОВ ЭПК"),
          QString::number(clean_epk),
          tr("Рейсы без срывов ЭПК и без превышений скорости") },
    };

    for (const Kpi &kpi : kpis)
    {
        kpi.caption->setText(kpi.title);
        kpi.value->setText(kpi.text);
        // Монохром: белые цифры, одинаковая тёмно-графитовая подложка и
        // тонкая нейтральная рамка у всех четырёх карточек (QSS вкладки)
        kpi.value->setStyleSheet(QStringLiteral(
            "color:#FFFFFF; font-size:26px; font-weight:bold;"));
        kpi.frame->setToolTip(kpi.tooltip);
        kpi.frame->setStyleSheet(QString());
        repolish(kpi.frame);
    }
}

//------------------------------------------------------------------------------
// Лестница карьеры машиниста в карточке курсанта: четыре ступени с требованиями.
// Пройденные - зелёные, текущая - красный акцент MAGISTRAL, будущие - серые.
//------------------------------------------------------------------------------
void MainWindow::paintProfileCareer(const int rank_idx)
{
    Q_UNUSED(rank_idx)

    // Значок, Имя и Фамилия и строка «Текущее звание» в шапке удостоверения
    // (Б/К или инициалы без класса, 3 КЛ / 2 КЛ / 1 КЛ после разблокировки)
    paintProfileHeader();

    struct Step
    {
        QLabel *marker;
        QLabel *name;
        QLabel *req;
    };
    const Step steps[] = {
        { ui->lblRankStep0Marker, ui->lblRankStep0Name, ui->lblRankStep0Req },
        { ui->lblRankStep1Marker, ui->lblRankStep1Name, ui->lblRankStep1Req },
        { ui->lblRankStep2Marker, ui->lblRankStep2Name, ui->lblRankStep2Req },
        { ui->lblRankStep3Marker, ui->lblRankStep3Name, ui->lblRankStep3Req },
    };
    QFrame *const connectors[] = {
        nullptr, ui->frmRankConnector1, ui->frmRankConnector2, ui->frmRankConnector3,
    };

    // Цвета: пройдено - зелёный, текущее - красный акцент, будущее - серый
    const QString color_active = QStringLiteral("#E2231A");
    const QString color_muted  = QStringLiteral("#5B6370");

    for (int i = 0; i < 4; ++i)
    {
        QString marker_style;
        QString name_style;
        QString req_style;

        if (i < rank_idx)
        {
            // Ступень пройдена
            marker_style = QStringLiteral(
                "QLabel{color:#0E1014; background-color:#7ABD8B; border-radius:10px;"
                " font-size:11px; font-weight:bold;}");
            name_style = QStringLiteral("color:#C9D1DC; font-size:14px; font-weight:600;");
            req_style = QStringLiteral("color:#98A2B3; font-size:13px;");
        }
        else if (i == rank_idx)
        {
            // Текущее звание - красный акцент
            marker_style = QStringLiteral(
                "QLabel{color:#FFFFFF; background-color:#E2231A; border-radius:10px;"
                " font-size:11px; font-weight:bold;}");
            name_style = QStringLiteral("color:#E6E9EF; font-size:14px; font-weight:600;");
            req_style = QStringLiteral("color:#C9D1DC; font-size:13px;");
        }
        else
        {
            // Будущее звание: пустой кружок и приглушённые подписи
            marker_style = QStringLiteral(
                "QLabel{border:1px solid #3A414C; border-radius:10px;"
                " background-color:#0E1014;}");
            name_style = QStringLiteral("color:#C9D1DC; font-size:14px; font-weight:600;");
            req_style = QStringLiteral("color:#5B6370; font-size:13px;");
        }

        steps[i].marker->setStyleSheet(marker_style);
        steps[i].marker->setText(i <= rank_idx ? QStringLiteral("✓") : QString());
        steps[i].name->setStyleSheet(name_style);
        steps[i].req->setStyleSheet(req_style);

        if (connectors[i] != nullptr)
        {
            connectors[i]->setStyleSheet(QStringLiteral(
                "background-color:%1;").arg(i <= rank_idx ? color_active : color_muted));
        }
    }

    // --- Галерея званий: погоны, статусы и полоска прогресса ---
    static const int goals[] = {500, 1500, 3000};
    const int exp = qMax(0, profileHistory.value("exp").toInt(0));

    for (int i = 0; i < 3; ++i)
    {
        const bool unlocked = exp >= goals[i];

        if (rankPhotos[i] != nullptr)
        {
            rankPhotos[i]->setUnlocked(unlocked);
        }
        if (rankCards[i] != nullptr)
        {
            // Нейтральная рамка у закрытых званий, красный акцент - у открытых
            rankCards[i]->setStyleSheet(unlocked
                ? QStringLiteral("QFrame[rankCard=\"true\"]{background-color:#161920;"
                                 " border:1px solid #E21A1A; border-radius:10px;}")
                : QStringLiteral("QFrame[rankCard=\"true\"]{background-color:#161920;"
                                 " border:1px solid #323948; border-radius:10px;}"));
        }
        if (rankStates[i] != nullptr)
        {
            rankStates[i]->setText(unlocked ? tr("ОТКРЫТО") : tr("ЗАКРЫТО"));
            rankStates[i]->setStyleSheet(unlocked
                ? QStringLiteral("color:#7ABD8B; font-size:12px; font-weight:bold;"
                                 " background:transparent;")
                : QStringLiteral("color:#E21A1A; font-size:12px; font-weight:bold;"
                                 " background:transparent;"));
        }
        if (rankNames[i] != nullptr)
        {
            rankNames[i]->setStyleSheet(unlocked
                ? QStringLiteral("color:#FFFFFF; font-size:14px; font-weight:600; background:transparent;")
                : QStringLiteral("color:#FFFFFF; font-size:14px; font-weight:600; background:transparent;"));
        }
    }

    // Полоска прогресса разблокировки: три равных сегмента по 33.3%.
    // Заполнение внутри сегмента - доля выполнения условий текущей ступени
    // (берётся самое слабое из трёх: рейсы, накат, средний балл). Сегмент
    // начинает заполняться только после разблокировки предыдущего звания,
    // поэтому 0 рейсов и 0 км дают строго 0%.
    const int unlocked_level = profileRankLevel();
    const int start_exp = unlocked_level == 0 ? 0 : goals[unlocked_level-1];
    const double progress = unlocked_level >= 3 ? 100.0 :
        qBound(0, (exp-start_exp)*100/(goals[unlocked_level]-start_exp), 100);

    if (rankProgress != nullptr)
    {
        // При нулевом прогрессе убираем красный чанк из стиля целиком:
        // полоска рисуется только тёмно-серым фоном
        rankProgress->setStyleSheet(
            qRound(progress) <= 0
                ? QStringLiteral("QProgressBar{background-color:#232730; border:0;"
                                 " border-radius:4px;}"
                                 "QProgressBar::chunk{background-color:transparent;"
                                 " border-radius:0px;}")
                : QStringLiteral("QProgressBar{background-color:#232730; border:0;"
                                 " border-radius:4px;}"
                                 "QProgressBar::chunk{background-color:#E2231A;"
                                 " border-radius:0px;}"));
        rankProgress->setValue(qRound(progress));
    }
}

//------------------------------------------------------------------------------
// Карточка рейса в «Истории выездов»: маршрут, локомотив, дата, накат,
// макс. скорость и крупный бейдж оценки справа. Плашка - QPushButton:
// клик по ней открывает полный протокол ИИ-инструктора за этот рейс.
//------------------------------------------------------------------------------
QWidget *MainWindow::buildTripCard(const QJsonObject &trip, const int row)
{
    const int raw_grade = trip.value("grade").toInt(0);
    const int trip_grade = raw_grade > 0 ? qBound(2, raw_grade, 5) : 0;

    // Дата рейса
    QString when = trip.value("started_at").toString();
    QDateTime dt = QDateTime::fromString(when, Qt::ISODateWithMs);
    if (!dt.isValid())
    {
        dt = QDateTime::fromString(when, Qt::ISODate);
    }
    if (dt.isValid())
    {
        when = dt.toString(QStringLiteral("dd.MM.yyyy  HH:mm"));
    }

    // Локомотив: «ТУ10-001»
    const QString loco = trip.value("locomotive").toString().isEmpty()
                             ? QStringLiteral("ТУ10")
                             : trip.value("locomotive").toString();
    QString loco_id = trip.value("loco_id").toString();
    if (loco_id.isEmpty())
    {
        loco_id = loco + QStringLiteral("-001");
    }

    // Сценарий (маршрут) и станция
    QString scenario = trip.value("scenario_title").toString();
    if (scenario.isEmpty())
    {
        scenario = trip.contains("trip_id") ? tr("Учебный рейс") : tr("Демонстрационный рейс");
    }
    const QString station = trip.value("station").toString();

    const double distance_km = trip.value("distance_m").toDouble() / 1000.0;
    const double max_speed = trip.value("max_speed_kmh").toDouble();
    const int epk = trip.value("epk_trips").toInt(0);
    const int overs = trip.value("overspeed_count").toInt(0);

    // Плашка-карточка: дочерние QLabel не перехватывают клик, его получает кнопка
    auto *card = new QPushButton(ui->lwProfileJournal);
    card->setObjectName(QStringLiteral("tripCard"));
    card->setCursor(Qt::PointingHandCursor);
    card->setFocusPolicy(Qt::NoFocus);
    card->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    card->setMinimumHeight(72);
    if (!station.isEmpty())
    {
        card->setToolTip(station);
    }

    auto *layout = new QHBoxLayout(card);
    layout->setContentsMargins(20, 9, 20, 9);
    layout->setSpacing(18);

    // Левая колонка: сценарий, локомотив, станция и дата
    auto *text_col = new QVBoxLayout();
    text_col->setSpacing(2);

    auto *title = new QLabel(scenario, card);
    title->setStyleSheet(QStringLiteral(
        "color:#E6E9EF; font-size:14px; font-weight:bold;"
        " background:transparent; border:none;"));
    text_col->addWidget(title);

    QString sub_text = loco_id;
    if (!station.isEmpty())
    {
        sub_text += QStringLiteral("  ·  ") + station;
    }
    if (!when.isEmpty())
    {
        sub_text += QStringLiteral("  ·  ") + when;
    }
    auto *sub = new QLabel(sub_text, card);
    sub->setStyleSheet(QStringLiteral(
        "color:#98A2B3; font-size:13px; background:transparent; border:none;"));
    text_col->addWidget(sub);

    layout->addLayout(text_col, 1);

    // Показатели рейса: опыт, накат, макс. скорость, ЭПК/превышения
    auto makeStat = [card](const QString &caption, const QString &value,
                           const QString &value_color = QStringLiteral("#E6E9EF")) -> QLayout *
    {
        auto *col = new QVBoxLayout();
        col->setSpacing(1);

        auto *val = new QLabel(value, card);
        val->setMinimumWidth(96);
        val->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
        val->setStyleSheet(QStringLiteral(
            "color:%1; font-size:14px; font-weight:bold;"
            " background:transparent; border:none;")
                               .arg(value_color));
        col->addWidget(val);

        auto *cap = new QLabel(caption, card);
        cap->setMinimumWidth(96);
        cap->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
        cap->setStyleSheet(QStringLiteral(
            "color:#98A2B3; font-size:13px; background:transparent; border:none;"));
        col->addWidget(cap);

        return col;
    };

    // EXP вынесен из бейджа оценки в отдельную колонку перед накатом:
    // положительное значение - зелёным, отрицательное - красным.
    const int default_exp_delta = raw_grade == 5 ? 250 : raw_grade == 4 ? 150
                                                               : raw_grade == 3 ? 50 : -100;
    const int exp_delta = trip.contains("exp_delta")
                              ? trip.value("exp_delta").toInt(default_exp_delta)
                              : default_exp_delta;
    const QString exp_color = exp_delta > 0 ? QStringLiteral("#7ABD8B")
                              : exp_delta < 0 ? QStringLiteral("#E2231A")
                                              : QStringLiteral("#E6E9EF");
    const QString exp_text = QStringLiteral("%1%2")
                                 .arg(exp_delta > 0 ? QStringLiteral("+") : QString())
                                 .arg(exp_delta);
    layout->addLayout(makeStat(tr("ОПЫТ, EXP"), exp_text, exp_color));
    layout->addLayout(makeStat(tr("НАКАТ, КМ"), QString::number(distance_km, 'f', 2)));
    layout->addLayout(makeStat(tr("МАКС. СКОРОСТЬ"),
                               tr("%1 км/ч").arg(max_speed, 0, 'f', 1)));
    layout->addLayout(makeStat(tr("ЭПК / ПРЕВЫШ."),
                               QStringLiteral("%1 / %2").arg(epk).arg(overs)));

    // Крупный бейдж оценки справа: только цифра (или «—») по центру квадрата,
    // цвет зависит от балла.
    const QString grade_color = trip_grade >= 5 ? QStringLiteral("#7ABD8B")
                              : trip_grade == 2 ? QStringLiteral("#E2231A")
                                                : QStringLiteral("#E6E9EF");
    auto *badge = new QLabel(trip_grade > 0 ? QString::number(trip_grade)
                                            : QStringLiteral("—"), card);
    badge->setFixedSize(56, 56);
    badge->setAlignment(Qt::AlignCenter);
    badge->setStyleSheet(QStringLiteral(
        "QLabel{color:%1; background-color:#0E1014; border:2px solid %1;"
        " border-radius:12px; font-size:26px; font-weight:bold; padding:0px;}").arg(grade_color));
    badge->setToolTip(trip.value("grade_title").toString());
    layout->addWidget(badge, 0, Qt::AlignVCenter);

    // Клик по карточке - сразу полный протокол этого рейса
    connect(card, &QPushButton::clicked, this, [this, row]()
    {
        QListWidgetItem *item = ui->lwProfileJournal->item(row);
        if (item == nullptr)
        {
            return;
        }
        ui->lwProfileJournal->setCurrentItem(item);
        slotProfileJournalSelected();
    });

    return card;
}

//------------------------------------------------------------------------------
// Карточка протокола: крупная оценка, бейджи-индикаторы и RichText-разбор
// ИИ-инструктора. Вызывается и для последнего рейса, и для выбранного в
// журнале. Пустой trip - приветственная памятка курсанта до первого рейса.
//------------------------------------------------------------------------------
void MainWindow::showProfileReport(const QJsonObject &trip)
{
    // Цвета состояний бейджей: зелёный - норма, красный - нарушение,
    // серый - нет данных
    const QString color_ok   = QStringLiteral("#7ABD8B");
    const QString color_bad  = QStringLiteral("#E2231A");
    const QString color_none = QStringLiteral("#98A2B3");

    const int grade = trip.contains("grade") ? qBound(2, trip.value("grade").toInt(2), 5) : 0;
    const QString grade_title = trip.value("grade_title").toString();
    const bool detail = trip.contains("metrics");   // разбор из журнала: есть разбор

    const QJsonObject metrics = trip.value("metrics").toObject();
    const bool has_metrics = !metrics.isEmpty();

    // --- Сводка: пробег, макс. скорость и балл за рейс ---
    const QString lead = tr("Пробег %1 · макс. %2 км/ч · балл %3/100")
                             .arg(QStringLiteral("%1 км").arg(metrics.value("distance_m").toDouble() / 1000.0, 0, 'f', 2),
                                  QString::number(metrics.value("max_speed_kmh").toDouble(), 'f', 1),
                                  QString::number(trip.value("score").toDouble(0.0), 'f', 1));

    // Дата рейса - под заголовком окна
    const QString when = trip.value("started_at").toString();
    QDateTime dt = QDateTime::fromString(when, Qt::ISODateWithMs);
    if (!dt.isValid())
    {
        dt = QDateTime::fromString(when, Qt::ISODate);
    }
    const QString when_text = dt.isValid()
                                  ? dt.toString(QStringLiteral("dd.MM.yyyy  HH:mm"))
                                  : QString();

    // --- RichText-разбор: QtRichText понимает лишь подмножество CSS, поэтому
    // разделы - таблицы (плашка + заголовок), маркеры - цветные «•», отступы -
    // неразрывные пробелы, разделитель - <hr>. ---
    QString html = QStringLiteral("<div style='font-family:Segoe UI; font-size:13px;'>");

    // Шапка: крупная оценка слева и сводка справа - одной таблицей
    const QString grade_color = grade == 5 ? color_ok
                              : grade == 2 ? color_bad
                                           : QStringLiteral("#E6E9EF");
    const int exp_delta = trip.value("exp_delta").toInt(0);
    const QString exp_text = QStringLiteral("%1%2 EXP")
        .arg(exp_delta > 0 ? QStringLiteral("+") : QString())
        .arg(exp_delta);
    const QString grade_border = QStringLiteral("#2A303D");
    html += QStringLiteral(
        "<table width='100%' cellspacing='0' cellpadding='0'><tr>"
        "<td width='68' valign='middle'><table width='52' height='52' cellspacing='0' cellpadding='4' "
        "style='background-color:#161920;border:1px solid %1;border-radius:10px;'><tr><td align='center'>"
        "<p style='color:%2; font-size:22pt; margin:0;'>%3</p></td></tr></table></td>"
        "<td valign='middle' style='padding-left:14px;'>"
        "<p style='color:#E6E9EF; font-size:16px; font-weight:bold; margin:0;'>%4</p>"
        "<p style='color:#9AA3B2; font-size:12px; margin:3px 0;'>%5</p>"
        "<p style='color:#E6E9EF; font-size:12px; font-weight:bold; margin:4px 0 0 0;'>%6</p>"
        "</td></tr></table>")
        .arg(grade_border, grade_color,
             grade > 0 ? QString::number(grade) : QStringLiteral("—"),
             (grade_title.isEmpty() ? tr("Разбор рейса") : grade_title).toHtmlEscaped(),
             lead.toHtmlEscaped(), exp_text.toHtmlEscaped());

    const int epk = metrics.value("epk_trips").toInt(0);
    const int overs = metrics.value("overspeed_count").toInt(0);

    const double distance_km = metrics.value("distance_m").toDouble() / 1000.0;
    const double max_speed = metrics.value("max_speed_kmh").toDouble();
    const int overspeed_seconds = metrics.value("overspeed_sec").toInt(0);
    QString conclusion;
    if (!has_metrics)
    {
        conclusion = tr("Подробные показатели рейса пока недоступны. Протокол содержит оценку и запись из журнала.");
    }
    else if (grade >= 4 && overs == 0 && epk == 0)
    {
        conclusion = tr("Рейс пройден уверенно: пробег %1 км, максимальная скорость %2 км/ч, без превышений скорости и срывов ЭПК.")
                         .arg(distance_km, 0, 'f', 2).arg(max_speed, 0, 'f', 1);
    }
    else
    {
        conclusion = tr("Поездка: %1 км, максимальная скорость %2 км/ч; превышений скорости — %3, срывов ЭПК — %4 (время превышения %5 с). Рекомендуется отработать отмеченные нарушения перед следующим выездом.")
                         .arg(distance_km, 0, 'f', 2).arg(max_speed, 0, 'f', 1)
                         .arg(overs).arg(epk).arg(overspeed_seconds);
    }
    html += QStringLiteral(
        "<p style='color:#7D8594;font-size:11px;font-weight:bold;letter-spacing:1px;"
        "margin:16px 0 6px 0;'>%1</p><p style='color:#E5E9F0;font-size:13px;margin:0;'>%2</p>")
        .arg(tr("ЗАКЛЮЧЕНИЕ ИНСТРУКТОРА"), conclusion.toHtmlEscaped());

    html += QStringLiteral("</div>");

    // Полный разбор - в аккуратном модальном окне поверх лаунчера
    showProfileReportDialog(html, when_text);
}

//------------------------------------------------------------------------------
// Диалог полного разбора ИИ-инструктора: тёмная карточка в стиле MAGISTRAL,
// RichText-разбор, кнопка «Закрыть». Открывается по клику на карточку
// рейса в «Истории выездов».
//------------------------------------------------------------------------------
void MainWindow::showProfileReportDialog(const QString &html, const QString &when_text)
{
    auto *overlay = new QFrame(this);
    overlay->setObjectName(QStringLiteral("profileReportOverlay"));
    overlay->setAttribute(Qt::WA_StyledBackground, true);
    overlay->setGeometry(rect());
    overlay->setFocusPolicy(Qt::StrongFocus);
    overlay->installEventFilter(this);
    overlay->setStyleSheet(QStringLiteral(
        "QFrame#profileReportOverlay{background-color:rgba(8,10,14,0.78);}"
        "QFrame#profileReportCard{background-color:#13161D;border:1px solid #262B36;border-radius:12px;}"
        "QTextBrowser#profileReportText{background:transparent;border:none;color:#E6E9EF;}"
        "QPushButton#profileReportClose{background-color:#1F242E;color:#FFFFFF;"
        "border:1px solid #353D4D;border-radius:8px;padding:8px 20px;font-weight:600;}"
        "QPushButton#profileReportClose:hover{background-color:#262C38;border-color:#0077FF;}"));
    auto *overlay_layout = new QVBoxLayout(overlay);
    overlay_layout->setContentsMargins(24, 20, 24, 20);
    overlay_layout->setAlignment(Qt::AlignCenter);
    auto *card = new QFrame(overlay);
    card->setObjectName(QStringLiteral("profileReportCard"));
    card->setFixedWidth(qMin(560, qMax(320, width() - 48)));
    card->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Maximum);
    auto *layout = new QVBoxLayout(card);
    layout->setContentsMargins(28, 24, 28, 24);
    layout->setSpacing(16);

    auto *caption = new QLabel(tr("ПРОТОКОЛ ИИ-ИНСТРУКТОРА"), card);
    caption->setStyleSheet(QStringLiteral(
        "color:#FFFFFF; font-size:13px; font-weight:bold; letter-spacing:0.5px;"));

    auto *tag = new QLabel(when_text.isEmpty() ? QString()
                                               : tr("Рейс от %1").arg(when_text), card);
    tag->setStyleSheet(QStringLiteral("color:#9AA3B2; font-size:12px;"));

    auto *header = new QHBoxLayout();
    header->setSpacing(10);
    header->addWidget(caption);
    header->addWidget(tag);
    header->addStretch(1);
    auto *cross = new QPushButton(QStringLiteral("×"), card);
    cross->setFixedSize(32, 32);
    cross->setCursor(Qt::PointingHandCursor);
    cross->setStyleSheet(QStringLiteral(
        "QPushButton{color:#98A2B3;background:transparent;border:none;font-size:22px;}"
        "QPushButton:hover{color:#FFFFFF;background:#262C38;border-radius:6px;}"));
    header->addWidget(cross);
    layout->addLayout(header);

    auto *browser = new QTextBrowser(card);
    browser->setObjectName(QStringLiteral("profileReportText"));
    browser->setOpenLinks(false);
    browser->setOpenExternalLinks(false);
    browser->setReadOnly(true);
    browser->setFrameShape(QFrame::NoFrame);
    browser->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    browser->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    browser->document()->setDocumentMargin(0);
    browser->setHtml(html);
    browser->setMinimumHeight(0);
    browser->setMaximumHeight(qMax(220, qMin(420, height() - 180)));
    layout->addWidget(browser);

    auto *buttons = new QHBoxLayout();
    buttons->setContentsMargins(0, 4, 0, 0);
    buttons->addStretch(1);
    auto *close = new QPushButton(tr("Закрыть"), card);
    close->setObjectName(QStringLiteral("profileReportClose"));
    close->setCursor(Qt::PointingHandCursor);
    close->setStyleSheet(QStringLiteral(
        "QPushButton{background:#1E222B;color:#FFFFFF;border:1px solid #2F3542;"
        "border-radius:8px;padding:8px 22px;font-size:13px;font-weight:600;}"
        "QPushButton:hover{background:#262B36;border-color:#404859;}"));
    connect(close, &QPushButton::clicked, overlay, &QWidget::deleteLater);
    connect(cross, &QPushButton::clicked, overlay, &QWidget::deleteLater);
    buttons->addWidget(close);
    layout->addLayout(buttons);

    browser->document()->adjustSize();
    const int content_height = browser->document()->size().height();
    const int available_browser_height = qMax(160, qMin(300, height() - 220));
    browser->setFixedHeight(qBound(160, content_height + 22,
                                   available_browser_height));
    card->adjustSize();
    overlay_layout->addWidget(card);
    overlay->show();
    overlay->raise();
    overlay->setFocus();
}

//------------------------------------------------------------------------------
// Клик по карточке журнала: открывается модальное окно с полным разбором
// ИИ-инструктора именно за этот рейс. Записи журнала не пересчитываются.
//------------------------------------------------------------------------------
void MainWindow::slotProfileJournalSelected()
{
    QListWidgetItem *item = ui->lwProfileJournal->currentItem();
    if (!item)
    {
        return;
    }

    const QVariant stored = item->data(Qt::UserRole);
    if (!stored.isValid())
    {
        return;
    }

    // Полный разбор ИИ-инструктора - в отдельном окне
    showProfileReport(stored.toJsonObject());
}

//------------------------------------------------------------------------------
// Разбор последнего рейса ИИ-инструктором: тихий фоновый Python
// (deploy\ai\instructor.py). Оценка и журнал мгновенные, локальные; скрипт
// сам атомарно пишет profile_history.json.
//------------------------------------------------------------------------------
void MainWindow::runInstructor(const bool show_tab)
{
    if (instructorProc.state() != QProcess::NotRunning)
    {
        // Перезапуск в процессе разбора: завершаем старый и ставим новый
        instructorProc.kill();
        instructorProc.waitForFinished(1000);
    }

    startInstructorProcess();

    if (show_tab)
    {
        ui->twMain->setCurrentWidget(ui->tab_profile);
        // Данные подтянутся сразу после завершения процесса (slotInstructorFinished)
        refreshProfile();
    }
}

void MainWindow::startInstructorProcess()
{
    const QString ai_dir = instructorAIDir();
    const QString script = ai_dir + QStringLiteral("/instructor.py");
    QString python = radioPythonExecutable();
#ifdef Q_OS_WIN
    if (python.endsWith(QStringLiteral("python.exe"), Qt::CaseInsensitive))
    {
        const QString pythonw = python.left(python.size() - 10) + QStringLiteral("pythonw.exe");
        if (QFileInfo::exists(pythonw)) python = pythonw;
    }
#endif

    if (!QFileInfo::exists(script))
    {
        instructorLog(ai_dir, QStringLiteral("script not found: %1").arg(script));
        refreshProfile();
        return;
    }

    instructorPending = true;
    instructorProc.setProgram(python);
    // --no-llm не передаём: instructor.py сам ограничивает LLM коротким
    // таймаутом (4 с) и работает в фоне, экспертный разбор от LLM не зависит.
    instructorProc.setArguments(QStringList() << QStringLiteral("-u")
                                              << script
                                              << QStringLiteral("--quiet"));
    instructorProc.setWorkingDirectory(ai_dir);
    instructorProc.start();

    if (!instructorProc.waitForStarted(5000))
    {
        instructorPending = false;
        instructorLog(ai_dir, QStringLiteral("python start failed: %1")
                                  .arg(instructorProc.errorString()));
        refreshProfile();
    }
}

//------------------------------------------------------------------------------
// Фоновый разбор рейса завершён (сразу после закрытия симулятора):
// гарантированное перечитывание журнала и KPI вкладки «Профиль».
//------------------------------------------------------------------------------
void MainWindow::slotInstructorFinished(int exitCode, QProcess::ExitStatus exitStatus)
{
    Q_UNUSED(exitStatus)
    instructorPending = false;

    // Имя, введённое во время разбора рейса: инструктор уже переписал журнал,
    // теперь дописываем driver_name в свежую версию
    if (!pendingDriverName.isEmpty())
    {
        const QString name = pendingDriverName;
        pendingDriverName.clear();
        const QString history_path = instructorAIDir() + QStringLiteral("/profile_history.json");
        QJsonObject history;
        QFile f(history_path);
        if (f.open(QIODevice::ReadOnly))
        {
            const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
            f.close();
            if (doc.isObject())
            {
                history = doc.object();
            }
        }
        history.insert(QStringLiteral("driver_name"), name);
        QSaveFile out(history_path);
        if (out.open(QIODevice::WriteOnly))
        {
            out.write(QJsonDocument(history).toJson(QJsonDocument::Indented));
            out.commit();
        }
    }

    refreshProfile();

    // Вкладка «Профиль» открыта - сразу показываем свежие данные
    if (ui->twMain->currentWidget() == ui->tab_profile)
    {
        showProfileReport(ui->lwProfileJournal->currentItem() == nullptr
                              ? QJsonObject()
                              : ui->lwProfileJournal->currentItem()->data(Qt::UserRole).toJsonObject());
    }

    if (exitCode != 0)
    {
        instructorLog(instructorAIDir(), QStringLiteral("instructor exit code %1").arg(exitCode));
    }
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MainWindow::closeEvent(QCloseEvent *event)
{
    // Сервис дежурного завершается корректно: пишем kill-файл в реальный
    // каталог deploy\ai (рядом с radio_dsp.py, а не в routes\ai) и
    // останавливаем управляемый процесс, если он был запущен лаунчером.
    {
        const QString ai_dir = radioAIDir();
        const QString kill_path = ai_dir + QStringLiteral("/radio_service_kill");
        const QString pid_path = ai_dir + QStringLiteral("/radio_dsp.pid");

        if (radioPidAlive(pid_path) || radioProc.state() != QProcess::NotRunning)
        {
            QFile kill(kill_path);
            if (kill.open(QIODevice::WriteOnly | QIODevice::Truncate))
            {
                kill.write(QDateTime::currentDateTime().toString(Qt::ISODate).toUtf8());
                kill.close();
            }
            stopRadioService();

            // Даём сервису до 3000 мс убрать свои файлы состояния и выйти,
            // но не подвешиваем закрытие лаунчера, если он уже завершился.
            for (int i = 0; i < 30 && radioPidAlive(pid_path); ++i)
            {
                QThread::msleep(100);
            }
        }

        // Если сервис уже не работает, kill-файл не должен остаться
        // следующей сессии «в наследство».
        if (!radioPidAlive(pid_path))
        {
            QFile::remove(kill_path);
        }
    }

    if (simulatorProc.state() == QProcess::ProcessState::Running)
    {
        // Не блокируем закрытие окна навсегда: terminateProcess уже пытается
        // завершить штатно и убить процесс по таймауту.
        terminateProcess(&simulatorProc);
    }

    event->accept();
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
bool MainWindow::terminateProcess(QProcess *proc) const
{
    if (proc == nullptr)
    {
        return false;
    }

    // Посылаем процессу SIGTERM
    proc->terminate();

    // Если он не завершился
    if (!proc->waitForFinished(PROC_WAIT_TIMEOUT))
    {
        // Посылаем SIGKILL
        proc->kill();

        // Ждем завершения
        return proc->waitForFinished(PROC_WAIT_TIMEOUT);
    }

    return true;
}

namespace {
class TrainBanner final : public QWidget
{
    const QPixmap train{":/images/images/magnistral_train.png"};

    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
        QPainterPath clip;
        clip.addRoundedRect(rect(), 16, 16);
        p.setClipPath(clip);
        QLinearGradient sky(0, 0, 0, height());
        sky.setColorAt(0, QColor("#343742"));
        sky.setColorAt(.42, QColor("#936554"));
        sky.setColorAt(.55, QColor("#393439"));
        sky.setColorAt(1, QColor("#18191D"));
        p.fillRect(rect(), sky);
        if (!train.isNull())
        {
            const QSize size = train.size().scaled(width()*9/10, height()*4/5, Qt::KeepAspectRatio);
            p.drawPixmap(QRect(width()-size.width()-width()/12, height()/30, size.width(), size.height()), train);
        }
        QLinearGradient shade(0, 0, 0, height());
        shade.setColorAt(.28, QColor(10,11,14,0));
        shade.setColorAt(.72, QColor(10,11,14,215));
        shade.setColorAt(1, QColor("#0B0C0F"));
        p.fillRect(rect(), shade);
    }
};

QDomElement readLauncher(QDomDocument &doc)
{
    QFile file(magistralLauncherXmlPath());
    if (!file.open(QIODevice::ReadOnly) || !doc.setContent(&file)) return {};
    return doc.documentElement().firstChildElement("Launcher");
}
}

void MainWindow::setupHome()
{
    auto *layout = ui->mainLayout;
    layout->setContentsMargins(0,0,0,0);
    // В окне подробностей остаются исходные списки, описания и настройки поездов.
    auto *details = new QDialog(this);
    details->setWindowTitle(tr("Параметры рейса"));
    details->resize(1100,620);
    layout->removeItem(ui->topRow);
    auto *body = new QVBoxLayout(details);
    body->addLayout(ui->topRow);
    layout->removeItem(ui->actionLayout);

    auto makeRow = [layout](int index) {
        auto *panel = new QFrame;
        panel->setProperty("card", true);
        auto *row = new QHBoxLayout(panel);
        row->setContentsMargins(20,12,12,12);
        row->setSpacing(10);
        layout->insertWidget(index, panel);
        return row;
    };
    auto *info = makeRow(0);
    auto *state = new QLabel;
    auto refresh = [this,state] {
        QDir dir(radioAIDir());
        state->setText(dir.exists("instructor.py") && dir.exists("radio_dsp.py")
            ? tr("●   ИИ-инструктор и ДСП установлены") : tr("●   Проверьте файлы ИИ в папке ai"));
    };
    refresh();
    connect(&simulatorProc, &QProcess::stateChanged, state, refresh);
    info->addWidget(state,1);
    info->addWidget(new QLabel(tr("GitHub")));
    info->addWidget(updateButton);

    auto *hero = new TrainBanner;
    hero->setMinimumHeight(340);
    layout->insertWidget(1, hero, 1);
    auto *grid = new QGridLayout(hero);
    grid->setContentsMargins(26,24,26,28);
    grid->setHorizontalSpacing(12);
    grid->setVerticalSpacing(8);
    grid->setRowStretch(0,1);
    auto *title = new QLabel(tr("МАГИСТРАЛЬ — Тренажёр ТУ10М-001"));
    title->setStyleSheet("background:transparent;color:#F3F4F6;font-size:32px;font-weight:700;border:none;padding:0 0 14px;");
    grid->addWidget(title,1,0,1,4);
    auto field = [grid](int col, const QString &name) {
        auto *label = new QLabel(name);
        label->setProperty("field",true);
        grid->addWidget(label,2,col);
        auto *box = new QComboBox;
        box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        box->setMinimumContentsLength(5);
        box->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
        box->setFixedHeight(44);
        box->setStyleSheet("QComboBox{min-height:42px;max-height:42px;background:#18191D;color:#F3F4F6;border:1px solid #343741;border-radius:10px;padding:0 12px;}"
                           "QComboBox:hover,QComboBox:focus{border-color:#2563EB;}"
                           "QComboBox::drop-down{border:none;width:28px;}"
                           "QComboBox::down-arrow{image:url(:/images/images/arrow-down.png);width:12px;height:8px;}"
                           "QAbstractItemView{background:#18191D;color:#F3F4F6;selection-background-color:#2563EB;}");
        grid->addWidget(box,3,col);
        grid->setColumnStretch(col, col==0 ? 10 : col==1 ? 7 : col==2 ? 8 : 4);
        label->setBuddy(box);
        return box;
    };
    auto bind = [](QComboBox *box, QListWidget *list) {
        box->setModel(list->model());
        box->setCurrentIndex(list->currentRow());
        QObject::connect(box,&QComboBox::currentIndexChanged,list,qOverload<int>(&QListWidget::setCurrentRow));
        QObject::connect(list,&QListWidget::currentRowChanged,box,&QComboBox::setCurrentIndex);
    };
    auto *route = field(0,tr("Маршрут"));
    bind(route,ui->lwRoutes);
    auto *scenario = field(1,tr("Сценарий"));
    scenario->setModel(ui->cbScenario->model());
    scenario->setCurrentIndex(ui->cbScenario->currentIndex());
    connect(scenario,&QComboBox::currentIndexChanged,ui->cbScenario,&QComboBox::setCurrentIndex);
    connect(ui->cbScenario,&QComboBox::currentIndexChanged,scenario,&QComboBox::setCurrentIndex);
    auto *train = field(2,tr("Состав"));
    bind(train,ui->lwTrains);
    for (auto *box : {route,scenario,train})
    {
        box->setToolTip(box->currentText());
        connect(box, &QComboBox::currentTextChanged, box, &QWidget::setToolTip);
    }
    departureTime = field(3,tr("Время старта"));
    for (int i=0; i<48; ++i)
    {
        QTime time(i/2, i%2*30);
        departureTime->addItem(time.toString("HH:mm"),time);
    }
    QDomDocument doc;
    const auto trip = readLauncher(doc).firstChildElement("Trip");
    const int time = departureTime->findText(trip.attribute("time"));
    departureTime->setCurrentIndex(time<0 ? MAGISTRAL_START_HOUR*2 : time);
    for (int i=0; i<route->count(); ++i)
        if (routes_info[i].route_dir_name == trip.attribute("route")) route->setCurrentIndex(i);
    for (int i=0; i<train->count(); ++i)
        if (trains_info[i].train_config_path == trip.attribute("train")) train->setCurrentIndex(i);
    const int saved = scenario->findData(trip.attribute("scenario"));
    if (saved>=0) scenario->setCurrentIndex(saved);

    auto save = [this] {
        QDomDocument config;
        auto root = readLauncher(config);
        if (root.isNull()) return;
        auto node = root.firstChildElement("Trip");
        if (node.isNull()) node = root.appendChild(config.createElement("Trip")).toElement();
        node.setAttribute("route",selectedRouteDirName);
        node.setAttribute("train",selectedTrain);
        node.setAttribute("scenario",ui->cbScenario->currentData().toString());
        node.setAttribute("time",departureTime->currentText());
        QSaveFile file(magistralLauncherXmlPath());
        const auto xml = config.toByteArray(4);
        if (!file.open(QIODevice::WriteOnly) || file.write(xml)!=xml.size() || !file.commit())
            qWarning() << file.errorString();
    };
    for (auto *box : {route,scenario,train,departureTime})
        connect(box,&QComboBox::currentIndexChanged,this,save,Qt::QueuedConnection);

    auto *footer = makeRow(layout->count());
    constexpr int buttonHeight = 44;
    footer->addWidget(railEventsCard, 1);
    tripStatus = new QLabel;
    info->insertWidget(1, tripStatus);
    tripStatus->setStyleSheet("color:#F3F4F6;font-size:16px;font-weight:600;");
    auto status = [this] {
        tripStatus->setText(is_start_button_to_stop_server ? tr("Рейс выполняется") :
            !ui->pbStartServer->isEnabled() ? tr("Выберите параметры рейса") :
            start_viewer_allowed ? QString() : tr("Графический клиент недоступен"));
        tripStatus->setVisible(!tripStatus->text().isEmpty());
    };
    status();
    connect(&simulatorProc,&QProcess::started,tripStatus,status);
    connect(&simulatorProc,&QProcess::finished,tripStatus,status);
    connect(scenario,&QComboBox::currentIndexChanged,tripStatus,status);
    auto *actions = new QFrame(ui->tab_settings);
    actions->setProperty("card", true);
    auto *row = new QHBoxLayout(actions);
    row->setContentsMargins(12, 12, 12, 12);
    row->setSpacing(10);
    auto action = [row](const QString &text) {
        auto *button = new QPushButton(text);
        button->setCursor(Qt::PointingHandCursor);
        row->addWidget(button, 1);
        return button;
    };
    connect(action(tr("Параметры рейса")), &QPushButton::clicked, details, &QDialog::exec);
    connect(action(tr("Проверить обновления")), &QPushButton::clicked, updateButton, &QPushButton::click);
    connect(action(tr("Ярлык на рабочий стол")), &QPushButton::clicked, this, [this] {
        QString error;
        if (!createDesktopShortcut(&error) && !error.isEmpty())
            QMessageBox::warning(this, tr("МАГИСТРАЛЬ"), error);
    });
    connect(action(tr("Остановить процессы")), &QPushButton::clicked, this, [this] {
        for (auto *proc : {&simulatorProc, &viewerProc, &mapProc})
            if (proc->state() != QProcess::NotRunning) terminateProcess(proc);
    });
    ui->settingsPageLayout->addWidget(actions);

    auto *start = ui->pbStartServer;
    start->setText(tr("В путь"));
    start->setFixedSize(200, buttonHeight);
    start->setStyleSheet(QStringLiteral(R"(
        QPushButton {
            min-height:44px; max-height:44px; padding:0; border:none; border-radius:10px;
            background:#E21A1A; color:#FFFFFF; font-size:17px; font-weight:700;
        }
        QPushButton[state="stop"] { background:#D94313; }
        QPushButton:hover { background:#C81414; }
        QPushButton:pressed { background:#A61010; }
        QPushButton:disabled { background:#252830; color:#9CA3AF; }
    )"));
    footer->addWidget(start, 0, Qt::AlignmentFlag::AlignVCenter);
    delete ui->actionLayout;
    ui->actionLayout = nullptr;
    ui->actionSpacer = nullptr;
}
