//------------------------------------------------------------------------------
// Автообновление лаунчера MAGISTRAL с GitHub.
//
// Кнопка «Обновить» стоит в нижней панели строго слева от «Запуск». По клику
// она переходит в состояние «Проверка...» (повторный клик заблокирован) и
// через GitHub API запрашивает последний релиз репозитория
// (releases/latest). Если релизов нет - берётся последний коммит ветки
// (commits/<branch>), а для коммита доступна только информация о новой
// сборке: автоматическое обновление требует архива релиза.
//
// Настройки лежат в deploy\bin\update_config.json:
//   github_repo     - owner/magistral-rrs (по умолчанию - не настроен)
//   branch          - main
//   current_version - установленная версия
//
// Архив обновления (.zip) распаковывается поверх deploy. Пользовательские
// файлы не затираются: deploy\ai\profile_history.json, deploy\bin\assets,
// deploy\bin\site_banner.png, deploy\bin\update_config.json и
// deploy\bin\rail_events.txt. После
// успешной установки лаунчер предлагается перезапустить.
//------------------------------------------------------------------------------

#include    "mainwindow.h"
#include    "ui_mainwindow.h"

#include    <QApplication>
#include    <QCoreApplication>
#include    <QCryptographicHash>
#include    <QDate>
#include    <QDateTime>
#include    <QEventLoop>
#include    <QDialog>
#include    <QDir>
#include    <QDirIterator>
#include    <QFile>
#include    <QFileInfo>
#include    <QHBoxLayout>
#include    <QJsonArray>
#include    <QJsonDocument>
#include    <QJsonObject>
#include    <QLabel>
#include    <QNetworkAccessManager>
#include    <QNetworkReply>
#include    <QNetworkRequest>
#include    <QProcess>
#include    "quiet-process.h"
#include    <QPushButton>
#include    <QRect>
#include    <QRegularExpression>
#include    <QSaveFile>
#include    <QStandardPaths>
#include    <QStringDecoder>
#include    <QStyle>
#include    <QTemporaryDir>
#include    <QTimer>
#include    <QVBoxLayout>
#include    <QVersionNumber>

namespace
{

// Репозиторий по умолчанию: пока это заглушка, проверка обновлений
// завершается информационным окном «репозиторий не настроен»
const char *DEFAULT_REPO = "owner/magistral-rrs";
const char *DEFAULT_BRANCH = "main";
const char *DEFAULT_VERSION = "1.0.0";

// Стиль кнопки «Обновить»: тот же формат, что у «Запуск» (та же высота,
// ширина, скругление и отступы), но фирменный красный MAGISTRAL.
//
// Высота и радиус продублированы прямо в селекторе и во всех состояниях,
// чтобы глобальный QSS темы (rrs-modern.qss: min-height 18px, padding 8px
// 16px, border-radius 8px) не пересчитывал размер кнопки по содержимому:
// иначе она выходит ниже и сильнее скруглена, чем «Запуск». Фон задаётся
// через background (не background-color): только так Qt-стиль рисует его в
// нажатом и неактивном состояниях.
const char *UPDATE_BUTTON_QSS =
    "QPushButton#pbUpdateLauncher{"
    " background:#E2231A;"
    " color:#FFFFFF;"
    " border:none;"
    " border-radius:8px;"
    " padding:0px;"
    " margin:0px;"
    " height:46px;"
    " min-height:46px;"
    " max-height:46px;"
    " min-width:240px;"
    " max-width:240px;"
    " font-size:10pt;"
    " font-weight:bold;}"
    "QPushButton#pbUpdateLauncher:hover{"
    " background:#FF2E24;"
    " border:none;"
    " border-radius:8px;"
    " padding:0px;"
    " height:46px;"
    " min-height:46px;"
    " max-height:46px;}"
    "QPushButton#pbUpdateLauncher:pressed{"
    " background:#B81B14;"
    " border:none;"
    " border-radius:8px;"
    " padding:0px;"
    " height:46px;"
    " min-height:46px;"
    " max-height:46px;}"
    "QPushButton#pbUpdateLauncher:focus{"
    " border:none;"
    " outline:none;}"
    "QPushButton#pbUpdateLauncher:disabled{"
    " background:#7A1A16;"
    " color:#F3C9C6;"
    " border:none;"
    " border-radius:8px;"
    " padding:0px;"
    " height:46px;"
    " min-height:46px;"
    " max-height:46px;}";

// Стиль кнопки «Запуск»: тот же формат, что у «Обновить» (UPDATE_BUTTON_QSS):
// та же фиксированная высота 46 px, ширина 240 px и скругление 8 px.
// Высота и радиус продублированы прямо в селекторе и во всех состояниях,
// чтобы глобальный QSS темы (rrs-modern.qss: min-height 18px, padding 8px
// 16px) не пересчитывал размер кнопки по содержимому. Цвет и состояния
// остаются штатными для «Запуск»: красная кнопка, при остановке - тёмный
// оттенок (property state="stop", значение подставляет paintStartButtonQss).
const char *START_BUTTON_QSS =
    "QPushButton#pbStartServer{"
    " background:#E2231A;"
    " color:#FFFFFF;"
    " border:none;"
    " border-radius:8px;"
    " padding:0px;"
    " margin:0px;"
    " height:46px;"
    " min-height:46px;"
    " max-height:46px;"
    " min-width:240px;"
    " max-width:240px;"
    " font-size:10pt;"
    " font-weight:bold;}"
    "QPushButton#pbStartServer:hover{"
    " background:#F03B30;"
    " border:none;"
    " border-radius:8px;"
    " padding:0px;"
    " height:46px;"
    " min-height:46px;"
    " max-height:46px;}"
    "QPushButton#pbStartServer:pressed{"
    " background:#B71C1C;"
    " border:none;"
    " border-radius:8px;"
    " padding:0px;"
    " height:46px;"
    " min-height:46px;"
    " max-height:46px;}"
    "QPushButton#pbStartServer:focus{"
    " border:none;"
    " outline:none;}"
    "QPushButton#pbStartServer:disabled{"
    " background:#7A1A16;"
    " color:#F3C9C6;"
    " border:none;"
    " border-radius:8px;"
    " padding:0px;"
    " height:46px;"
    " min-height:46px;"
    " max-height:46px;}";

// Файл настроек автообновления лежит рядом с launcher.exe (deploy\bin)
const char *UPDATE_CONFIG_NAME = "update_config.json";

// Временный каталог загрузки архива обновления
const char *UPDATE_TMP_SUBDIR = "MAGISTRAL/update";

//------------------------------------------------------------------------------
/// Архив релиза GitHub обычно содержит один каталог-обёртку
/// (owner-repo-1.2.3\...): если в корне нет ни deploy, ни launcher.exe,
/// распаковывать нужно из единственного каталога.
//------------------------------------------------------------------------------
QString findUpdateRoot(const QString &extract_dir)
{
    QDir dir(extract_dir);
    if (dir.exists(QStringLiteral("deploy"))
        || QFileInfo::exists(dir.absoluteFilePath(QStringLiteral("launcher.exe"))))
    {
        return dir.absolutePath();
    }

    const QFileInfoList dirs = dir.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot);
    if (dirs.size() == 1)
    {
        QDir sub(dirs.first().absoluteFilePath());
        if (sub.exists(QStringLiteral("deploy"))
            || QFileInfo::exists(sub.absoluteFilePath(QStringLiteral("launcher.exe"))))
        {
            return sub.absolutePath();
        }
    }

    return dir.absolutePath();
}

//------------------------------------------------------------------------------
/// Копирование содержимого архива поверх deploy. Возвращает количество
/// скопированных файлов; в ошибку пишется первая причина сбоя.
//------------------------------------------------------------------------------
int copyUpdateOverDeploy(const QString &source_root,
                         const QString &deploy_dir,
                         QString &error)
{
    int copied = 0;

    QDirIterator it(source_root,
                    QDir::Files | QDir::NoDotAndDotDot,
                    QDirIterator::Subdirectories);
    while (it.hasNext())
    {
        const QString src = it.next();
        QString rel = QDir(source_root).relativeFilePath(src);
        rel.replace('\\', '/');

        const QString lower = rel.toLower();
        bool from_deploy = false;

        if (lower.startsWith(QStringLiteral("deploy/")))
        {
            rel = rel.mid(7);
            from_deploy = true;
        }
        else if (!(lower == QStringLiteral("launcher.exe")
                   || lower.startsWith(QStringLiteral("bin/"))
                   || lower == QStringLiteral("site_banner.png")
                   || lower.startsWith(QStringLiteral("ai/"))
                   || lower.startsWith(QStringLiteral("assets/"))))
        {
            // Документация, исходники и служебные файлы репозитория
            continue;
        }

        // Защита от выхода за пределы deploy: никаких .., абсолютных путей
        // и дисковых префиксов в именах файлов архива.
        const QString clean_rel = QDir::cleanPath(rel);
        if (clean_rel.isEmpty()
            || clean_rel == QStringLiteral(".")
            || clean_rel == QStringLiteral("..")
            || clean_rel.startsWith(QStringLiteral("../"))
            || clean_rel.contains(QStringLiteral("/../"))
            || clean_rel.startsWith(QLatin1Char('/'))
            || QRegularExpression(QStringLiteral("^[A-Za-z]:")).match(clean_rel).hasMatch())
        {
            continue;
        }
        rel = clean_rel;

        // Пользовательские данные и секреты не затираются
        const QString dest_rel = from_deploy ? rel : QStringLiteral("bin/") + rel;
        const QString lower_dest = dest_rel.toLower();
        if (lower_dest == QStringLiteral("ai/profile_history.json")
            || lower_dest == QStringLiteral("bin/ai/profile_history.json")
            || lower_dest == QStringLiteral("ai/vk_link_state.json")
            || lower_dest == QStringLiteral("ai/vk_token.txt")
            || lower_dest.startsWith(QStringLiteral("bin/assets/"))
            || lower_dest == QStringLiteral("bin/site_banner.png")
            || lower_dest == QStringLiteral("bin/update_config.json")
            || lower_dest == QStringLiteral("bin/rail_events.txt"))
        {
            continue;
        }

        const QString deploy_root = QDir::cleanPath(QDir(deploy_dir).absolutePath());
        QString dst = QDir::cleanPath(QDir(deploy_root).absoluteFilePath(dest_rel));
        if (!dst.startsWith(deploy_root + QLatin1Char('/'), Qt::CaseInsensitive))
        {
            continue;
        }

        // Запущенный launcher.exe на Windows нельзя перезаписать: новый файл
        // кладётся рядом как launcher.exe.new и подменяется при перезапуске.
        if (dst.compare(QDir::cleanPath(QCoreApplication::applicationFilePath()),
                        Qt::CaseInsensitive) == 0)
        {
            dst += QStringLiteral(".new");
        }

        QDir().mkpath(QFileInfo(dst).absolutePath());

        QFile::remove(dst);
        if (!QFile::copy(src, dst))
        {
            error = MainWindow::tr("Не удалось записать файл %1").arg(QDir::toNativeSeparators(dst));
            return -1;
        }
        ++copied;
    }

    return copied;
}

//------------------------------------------------------------------------------
/// Информационное окно проверки обновления: тёмная карточка MAGISTRAL,
/// заголовок, текст и одна кнопка. Модальное, по центру лаунчера.
//------------------------------------------------------------------------------
void showUpdateMessage(QWidget *parent, const QString &title, const QString &text)
{
    QDialog *dialog = new QDialog(parent);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(QStringLiteral("MAGISTRAL"));
    dialog->setMinimumWidth(420);
    dialog->setStyleSheet(QStringLiteral(
        "QDialog{background-color:#0E1014;}"
        "QLabel#updateTitle{color:#C9D1DC;font-size:16px;font-weight:bold;"
        " letter-spacing:1px;}"
        "QLabel#updateText{color:#E6E9EF;font-size:14px;}"
        "QPushButton{background-color:#1B2028;color:#FFFFFF;border:1px solid #2B323E;"
        " border-radius:8px;padding:9px 28px;font-size:14px;font-weight:bold;}"
        "QPushButton:hover{background-color:#20262F;border:1px solid #E2231A;}"
        "QPushButton:pressed{background-color:#151A21;}"));

    auto *layout = new QVBoxLayout(dialog);
    layout->setContentsMargins(22, 20, 22, 18);
    layout->setSpacing(14);

    auto *caption = new QLabel(title, dialog);
    caption->setObjectName(QStringLiteral("updateTitle"));
    caption->setWordWrap(true);
    layout->addWidget(caption);

    auto *body = new QLabel(text, dialog);
    body->setObjectName(QStringLiteral("updateText"));
    body->setWordWrap(true);
    body->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(body);

    auto *buttons = new QHBoxLayout();
    buttons->addStretch(1);
    auto *ok = new QPushButton(MainWindow::tr("Понятно"), dialog);
    ok->setCursor(Qt::PointingHandCursor);
    QObject::connect(ok, &QPushButton::clicked, dialog, &QDialog::accept);
    buttons->addWidget(ok);
    layout->addLayout(buttons);

    dialog->open();
}

} // namespace

//------------------------------------------------------------------------------
// Путь к настройкам автообновления: update_config.json рядом с launcher.exe
// (deploy\bin). Если exe запущен из временного каталога - deploy\bin от
// рабочего каталога.
//------------------------------------------------------------------------------
QString MainWindow::updateConfigPath() const
{
    const QString exe_dir = QCoreApplication::applicationDirPath();
    return QDir::cleanPath(exe_dir + QStringLiteral("/") + QString(UPDATE_CONFIG_NAME));
}

//------------------------------------------------------------------------------
// Чтение update_config.json. Файла нет или он повреждён - создаётся заново
// с настройками по умолчанию: репозиторий owner/magistral-rrs ещё не
// настроен, ветка main, версия 1.0.0.
//------------------------------------------------------------------------------
bool MainWindow::loadUpdateConfig(QJsonObject &cfg)
{
    const QString path = updateConfigPath();
    QFile f(path);
    bool need_save = false;

    if (f.open(QIODevice::ReadOnly))
    {
        const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
        f.close();
        if (doc.isObject())
        {
            cfg = doc.object();
        }
        else
        {
            need_save = true;
        }
    }
    else
    {
        need_save = true;
    }

    if (!cfg.value(QStringLiteral("github_repo")).isString()
        || cfg.value(QStringLiteral("github_repo")).toString().trimmed().isEmpty())
    {
        cfg.insert(QStringLiteral("github_repo"), QString::fromLatin1(DEFAULT_REPO));
        need_save = true;
    }
    if (!cfg.value(QStringLiteral("branch")).isString()
        || cfg.value(QStringLiteral("branch")).toString().trimmed().isEmpty())
    {
        cfg.insert(QStringLiteral("branch"), QString::fromLatin1(DEFAULT_BRANCH));
        need_save = true;
    }
    if (!cfg.value(QStringLiteral("current_version")).isString()
        || cfg.value(QStringLiteral("current_version")).toString().trimmed().isEmpty())
    {
        cfg.insert(QStringLiteral("current_version"), QString::fromLatin1(DEFAULT_VERSION));
        need_save = true;
    }

    if (need_save)
    {
        saveUpdateConfig(cfg);
    }

    updateRepoUnconfigured =
        cfg.value(QStringLiteral("github_repo")).toString().trimmed()
            == QString::fromLatin1(DEFAULT_REPO);

    return true;
}

//------------------------------------------------------------------------------
// Атомарная запись настроек автообновления
//------------------------------------------------------------------------------
bool MainWindow::saveUpdateConfig(const QJsonObject &cfg)
{
    QSaveFile out(updateConfigPath());
    if (!out.open(QIODevice::WriteOnly))
    {
        return false;
    }

    out.write(QJsonDocument(cfg).toJson(QJsonDocument::Indented));
    return out.commit();
}

//------------------------------------------------------------------------------
// Сравнение версий вида 1.2.3 (суффикс "-v" и прочее отбрасывается):
// true, если candidate новее current
//------------------------------------------------------------------------------
bool MainWindow::isNewerVersion(const QString &candidate, const QString &current)
{
    auto normalize = [](const QString &v) -> QVersionNumber
    {
        QString s = v.trimmed();
        if (s.startsWith('v', Qt::CaseInsensitive))
        {
            s.remove(0, 1);
        }

        QList<int> parts;
        for (const QString &part : s.split(QLatin1Char('.')))
        {
            bool ok = false;
            const int n = part.section(QLatin1Char('-'), 0, 0).toInt(&ok);
            parts.append(ok ? n : 0);
            if (!ok)
            {
                break;
            }
        }

        return QVersionNumber(parts);
    };

    const QVersionNumber a = normalize(candidate);
    const QVersionNumber b = normalize(current);
    return QVersionNumber::compare(a, b) > 0;
}

//------------------------------------------------------------------------------
// Кнопка «Обновить»: тот же ряд, что и «Запуск», строго слева от неё и
// абсолютно того же формата: высота, ширина, политика размера и скругление
// копируются у pbStartServer. Цвет - фирменный красный MAGISTRAL.
// Вставка идёт в actionLayout перед кнопкой запуска.
//------------------------------------------------------------------------------
void MainWindow::setupUpdateButton()
{
    updateManager = new QNetworkAccessManager(this);

    QPushButton *start = ui->pbStartServer;

    updateButton = new QPushButton(tr("Обновить"), ui->tab_local_server);
    updateButton->setObjectName(QStringLiteral("pbUpdateLauncher"));
    updateButton->setCursor(Qt::PointingHandCursor);
    updateButton->setToolTip(tr("Проверить обновления лаунчера на GitHub"));

    // Высота - как у «Запуск» (46 px из формы; height() до показа окна ещё
    // 0). Ширину целиком задаёт раскладка нижней панели (stretch 1 из 4+1+1,
    // см. alignActionRowToColumns): жёстких setFixedWidth нет.
    const int button_h = start->minimumHeight() > 0 ? start->minimumHeight() : 46;

    updateButton->setMinimumHeight(button_h);
    updateButton->setMaximumHeight(button_h);
    updateButton->setMinimumWidth(0);
    updateButton->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    updateButton->setStyleSheet(QString::fromLatin1(UPDATE_BUTTON_QSS));

    auto *action_layout = qobject_cast<QHBoxLayout *>(ui->actionLayout);
    if (action_layout != nullptr)
    {
        // Строго слева от «Запуск»: ищем её позицию в ряду
        const int idx = action_layout->indexOf(start);
        if (idx >= 0)
        {
            action_layout->insertWidget(idx, updateButton);
        }
        else
        {
            action_layout->addWidget(updateButton);
        }
    }
    else
    {
        // Форма без ряда действий: встаём рядом с кнопкой запуска
        updateButton->setParent(start->parentWidget());
        updateButton->move(qMax(0, start->x() - updateButton->width() - 10), start->y());
    }

    // Клик при запросе на проверку обновлений при запуске игнорируется
    connect(updateButton, &QPushButton::clicked, this, &MainWindow::slotCheckUpdates);

    // «Запуск» приводится к точно такому же объёму: та же фиксированная
    // высота и ширина, то же скругление (см. START_BUTTON_QSS)
    setupStartButton();

    // Карточка «В этот день»: строго слева от «Обновить», той же высоты
    setupRailEventsCard();

    // Нижняя панель встаёт в сетку трёх верхних колонок: карточка - под
    // «Маршрут + Поезд», кнопки - под «Сценарий» (по половине)
    alignActionRowToColumns();
}

//------------------------------------------------------------------------------
// Кнопка «Запуск» в объёме «Обновить»: та же высота 46 px и свой QSS с
// height/min-height/max-height 46 px, padding 0 и border-radius 8 px.
// Глобальная тема иначе задаёт для кнопок min-height 18 px и padding
// 8px 16px, из-за чего «Запуск» ниже и иначе скруглена. Ширину целиком
// задаёт раскладка нижней панели: alignActionRowToColumns отдаёт кнопке
// половину колонки «Сценарий» (stretch 1 из 4+1+1).
//------------------------------------------------------------------------------
void MainWindow::setupStartButton()
{
    QPushButton *start = ui->pbStartServer;

    const int button_h = start->minimumHeight() > 0 ? start->minimumHeight() : 46;

    start->setMinimumHeight(button_h);
    start->setMaximumHeight(button_h);
    start->setMinimumWidth(0);
    start->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    start->setStyleSheet(QString::fromLatin1(START_BUTTON_QSS));

    // Тёмный оттенок «Остановка» (property state="stop") перекрывает базовый
    // стиль; переполировка применяет его сразу, не дожидаясь первого нажатия
    start->setProperty("state", QVariant());
    start->style()->unpolish(start);
    start->style()->polish(start);
    start->update();
}

//------------------------------------------------------------------------------
// Нижняя панель по фактическим координатам трёх верхних колонок.
//
// Вместо приблизительного stretch-соотношения считываются реальные края
// колонок (gbRoute - «Маршрут», gbTrain - «Поезд», gbScenario - «Сценарий»),
// переведённые в координаты родителя actionLayout:
//   левый отступ ряда     = col1.left() - left0;
//   правый отступ ряда    = (parent.right - col3.right) - left0;
//   spacing ряда          = col2.left() - col1.right();
//   ширина карточки       = col2.right() - col1.left()   (Маршрут + Поезд);
//   ширина каждой кнопки  = (col3.width() - spacing) / 2 (половины Сценария).
// При таких ширинах сумма трёх элементов плюс два spacing в точности равна
// ширине ряда, поэтому лишней свободы нет и кнопка «Запуск» упирается в
// правый край «Сценарий», а карточка начинается от левого края «Маршрут».
// Вызывается при показе окна, смене вкладки и изменении размера окна.
//------------------------------------------------------------------------------
void MainWindow::alignActionRowToColumns()
{
    auto *action_layout = qobject_cast<QHBoxLayout *>(ui->actionLayout);
    if (action_layout == nullptr || railEventsCard == nullptr || updateButton == nullptr
        || ui->pbStartServer == nullptr || ui->gbRoute == nullptr
        || ui->gbTrain == nullptr || ui->gbScenario == nullptr)
    {
        return;
    }

    QWidget *row_parent = action_layout->parentWidget();
    if (row_parent == nullptr)
    {
        return;
    }

    QPushButton *start = ui->pbStartServer;

    // Края колонок в координатах родителя ряда. Родители у колонок и ряда
    // общие (страница «Одиночная игра»), но на случай промежуточных
    // контейнеров края считаются от их собственных родителей.
    const QRect r1(ui->gbRoute->mapTo(row_parent, QPoint(0, 0)), ui->gbRoute->size());
    const QRect r2(ui->gbTrain->mapTo(row_parent, QPoint(0, 0)), ui->gbTrain->size());
    const QRect r3(ui->gbScenario->mapTo(row_parent, QPoint(0, 0)), ui->gbScenario->size());

    // До раскладки верхних колонок (окно ещё не показано) размеры нулевые:
    // откладываем выравнивание до первого показа/изменения размера
    if (r1.width() <= 0 || r2.width() <= 0 || r3.width() <= 0)
    {
        return;
    }

    // Смещение ряда внутри родителя (на случай ненулевого левого отступа)
    const int left0 = action_layout->geometry().left();

    // Точный зазор между первой и второй колонками
    const int spacing = qMax(0, r2.left() - r1.right() - 1);

    // Отступы ряда, чтобы крайние границы совпали с колонками пиксель в пиксель
    const int left = qMax(0, r1.left() - left0);
    const int right = qMax(0, (row_parent->width() - r3.right() - 1) - left0);

    // Ширины: карточка - «Маршрут + Поезд», кнопки - по половине «Сценария»
    const int card_w = qMax(0, r2.right() - r1.left() + 1);
    const int button_w = qMax(0, (r3.width() - spacing) / 2);

    // Кнопки держат точную ширину: политика Fixed по горизонтали и
    // фиксированная ширина, чтобы раскладка не перераспределяла свободное место
    for (QPushButton *button : { updateButton, start })
    {
        button->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
        button->setFixedWidth(button_w);
    }

    // Ряд пересобирается заново: пружины и спейсеры формы убираются
    while (QLayoutItem *item = action_layout->takeAt(0))
    {
        delete item;
    }

    action_layout->setContentsMargins(left, 0, right, 0);
    action_layout->setSpacing(spacing);

    // Карточка растягивается на остаток (обычно ровно card_w), но не уже
    // ширины «Маршрут + Поезд» и не шире неё
    railEventsCard->setMinimumWidth(card_w);
    railEventsCard->setMaximumWidth(card_w);
    railEventsCard->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);

    action_layout->addWidget(railEventsCard, 0);
    action_layout->addWidget(updateButton, 0);
    action_layout->addWidget(start, 0);

    action_layout->invalidate();
}

//------------------------------------------------------------------------------
// Карточка «В этот день»: дата слева, событие справа. Файл
// deploy\bin\rail_events.txt (Блокнот, UTF-8 с BOM или без). Форматы строк:
//   ДД.ММ - Текст, ДД.ММ.ГГГГ - Текст, разделитель -, —, – или :
// Строки, начинающиеся с # или //, считаются комментариями.
//------------------------------------------------------------------------------
void MainWindow::setupRailEventsCard()
{
    QPushButton *anchor = updateButton != nullptr ? updateButton : ui->pbStartServer;

    // Высота карточки точно как у кнопок «Обновить» и «Запуск»
    const int card_h = anchor->minimumHeight() > 0 ? anchor->minimumHeight() : 46;

    railEventsCard = new QFrame(ui->tab_local_server);
    railEventsCard->setObjectName(QStringLiteral("frmRailEvents"));
    railEventsCard->setFixedHeight(card_h);
    railEventsCard->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    railEventsCard->setCursor(Qt::ArrowCursor);
    railEventsCard->setStyleSheet(QString::fromLatin1(
        "QFrame#frmRailEvents{"
        " background-color:#161A20;"
        " border:1px solid #252A34;"
        " border-radius:6px;}"
        "QLabel#lblRailEventsDate{"
        " color:#E2231A;"
        " font-size:12px;"
        " font-weight:bold;"
        " letter-spacing:0.5px;}"
        "QLabel#lblRailEventsText{"
        " color:#E8ECF2;"
        " font-size:13px;}"));

    auto *card_layout = new QHBoxLayout(railEventsCard);
    card_layout->setContentsMargins(14, 0, 14, 0);
    card_layout->setSpacing(14);

    const QString date_tag = QDate::currentDate().toString(QStringLiteral("dd.MM"))
                             + QStringLiteral(" · В ЭТОТ ДЕНЬ");

    railEventsDate = new QLabel(date_tag, railEventsCard);
    railEventsDate->setObjectName(QStringLiteral("lblRailEventsDate"));
    railEventsDate->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Preferred);
    railEventsDate->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    card_layout->addWidget(railEventsDate);

    railEventsText = new QLabel(railEventsCard);
    railEventsText->setObjectName(QStringLiteral("lblRailEventsText"));
    railEventsText->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    railEventsText->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    railEventsText->setWordWrap(true);
    card_layout->addWidget(railEventsText, 1);

    railEventsCard->setToolTip(tr("Событие на текущую дату из rail_events.txt"));

    // Изменение размера страницы и самого ряда (окно, вкладки, раскладка):
    // нижняя панель перевыравнивается по фактическим координатам колонок
    ui->tab_local_server->installEventFilter(this);
    if (railEventsCard->parentWidget() != nullptr
        && railEventsCard->parentWidget() != ui->tab_local_server)
    {
        railEventsCard->parentWidget()->installEventFilter(this);
    }

    // В ряд карточка попадает в alignActionRowToColumns (2 части ширины)
    refreshRailEventsCard();
}

//------------------------------------------------------------------------------
// Путь к rail_events.txt: рядом с launcher.exe (deploy\bin)
//------------------------------------------------------------------------------
QString MainWindow::railEventsPath() const
{
    return QDir::cleanPath(QCoreApplication::applicationDirPath()
                           + QStringLiteral("/rail_events.txt"));
}

//------------------------------------------------------------------------------
// Чтение rail_events.txt (UTF-8, BOM стандартного Блокнота отбрасывается
// QStringDecoder). Файла нет - создаётся пример на сегодняшнюю дату.
//------------------------------------------------------------------------------
QString MainWindow::readRailEventsFile() const
{
    const QString path = railEventsPath();
    QFile f(path);

    if (!f.open(QIODevice::ReadOnly))
    {
        // Первый запуск: файл-пример с событием на текущую дату
        QFile example(path);
        if (example.open(QIODevice::WriteOnly | QIODevice::Truncate))
        {
            const QString today = QDate::currentDate().toString(QStringLiteral("dd.MM"));
            const QString sample =
                tr("Файл событий «В этот день» для лаунчера MAGISTRAL.\r\n"
                   "Формат строки: ДД.ММ - Текст события (или ДД.ММ.ГГГГ - Текст события).\r\n"
                   "Разделитель: -, —, – или :. Строки, начинающиеся с #, не выводятся.\r\n\r\n"
                   "%1 - В 1924 году в СССР совершил первый испытательный рейс "
                   "тепловоз Щэл1 конструкции Якова Гаккеля.\r\n")
                    .arg(today);
            example.write(sample.toUtf8());
            example.close();
        }
        return QString();
    }

    const QByteArray data = f.readAll();
    f.close();

    QStringDecoder decoder(QStringDecoder::Utf8);
    return decoder.decode(data);
}

//------------------------------------------------------------------------------
// Разбор строки «ДД.ММ - Текст», «ДД.ММ.ГГГГ - Текст», «ДД.ММ : Текст» и
// т. п. Возвращает текст события, если строка приходится на текущий день
// (и, если год указан, на текущий год); иначе пустую строку.
//------------------------------------------------------------------------------
QString MainWindow::railEventForToday(const QString &text) const
{
    static const QRegularExpression re(
        QStringLiteral(R"(^\s*(\d{1,2})[.\/](\d{1,2})(?:[.\/](\d{2,4}))?\s*[-—–:]+\s*(.+?)\s*$)"));

    const QDate today = QDate::currentDate();
    const QStringList lines = text.split(QRegularExpression(QStringLiteral("\r\n|\n|\r")));

    for (const QString &line : lines)
    {
        const QString trimmed = line.trimmed();
        if (trimmed.isEmpty()
            || trimmed.startsWith(QLatin1Char('#'))
            || trimmed.startsWith(QStringLiteral("//")))
        {
            continue;
        }

        const QRegularExpressionMatch m = re.match(trimmed);
        if (!m.hasMatch())
        {
            continue;
        }

        const int day = m.captured(1).toInt();
        const int month = m.captured(2).toInt();
        const QString year_str = m.captured(3);
        const QString event = m.captured(4).trimmed();

        if (day != today.day() || month != today.month() || event.isEmpty())
        {
            continue;
        }

        // Год необязателен: «ДД.ММ» - событие повторяется каждый год
        if (!year_str.isEmpty())
        {
            int year = year_str.toInt();
            if (year < 100)
            {
                year += 2000;
            }
            if (year != today.year())
            {
                continue;
            }
        }

        return event;
    }

    return QString();
}

//------------------------------------------------------------------------------
// Текст карточки по текущей дате: событие из файла или нейтральная запись
//------------------------------------------------------------------------------
void MainWindow::refreshRailEventsCard()
{
    if (railEventsText == nullptr)
    {
        return;
    }

    const QString event = railEventForToday(readRailEventsFile());
    railEventsText->setText(event.isEmpty()
                                ? tr("Событий на эту дату в rail_events.txt пока не добавлено")
                                : event);
}


//------------------------------------------------------------------------------
// Вид кнопки на время проверки/загрузки: текст «Проверка...», клик
// блокируется до завершения запроса
//------------------------------------------------------------------------------
void MainWindow::setUpdateButtonBusy(bool busy)
{
    updateBusy = busy;
    if (updateButton == nullptr)
    {
        return;
    }

    updateButton->setEnabled(!busy);
    updateButton->setText(busy ? tr("Проверка...") : tr("Обновить"));
}

//------------------------------------------------------------------------------
// Информационное окно о результате проверки обновления
//------------------------------------------------------------------------------
void MainWindow::showUpdateInfo(const QString &title, const QString &text)
{
    showUpdateMessage(this, title, text);
}

//------------------------------------------------------------------------------
// Проверка обновлений по кнопке «Обновить».
//  - репозиторий не настроен (owner/magistral-rrs) - окно «не настроен»;
//  - сеть недоступна - окно «нет подключения»;
//  - релиз новее current_version - загрузка архива и распаковка в deploy;
//  - релизов нет - информация о последнем коммите ветки;
//  - версия актуальна - окно «установлена актуальная версия».
//------------------------------------------------------------------------------
void MainWindow::slotCheckUpdates()
{
    if (updateBusy)
    {
        return;
    }

    QJsonObject cfg;
    loadUpdateConfig(cfg);

    if (updateRepoUnconfigured)
    {
        showUpdateInfo(tr("Обновления ещё не настроены"),
                       tr("В файле %1 укажите адрес GitHub-репозитория проекта "
                          "в поле \"github_repo\" (например, magistral-rrs/launcher).\n\n"
                          "Пока репозиторий не настроен, проверка обновлений недоступна.")
                           .arg(QDir::toNativeSeparators(updateConfigPath())));
        return;
    }

    if (updateManager == nullptr)
    {
        updateManager = new QNetworkAccessManager(this);
    }

    setUpdateButtonBusy(true);

    const QString repo = cfg.value(QStringLiteral("github_repo")).toString().trimmed();
    const QString branch = cfg.value(QStringLiteral("branch")).toString().trimmed();

    // GitHub API: последний опубликованный релиз. Нет релизов (404) -
    // переходим к последнему коммиту ветки.
    QNetworkRequest req(QUrl(QStringLiteral("https://api.github.com/repos/%1/releases/latest")
                                 .arg(repo)));
    req.setRawHeader("Accept", "application/vnd.github+json");
    req.setRawHeader("User-Agent", "MAGISTRAL-launcher-updater");
    req.setTransferTimeout(15000);

    QNetworkReply *reply = updateManager->get(req);

    connect(reply, &QNetworkReply::finished, this, [this, reply, cfg, repo, branch]()
    {
        reply->deleteLater();
        const QByteArray data = reply->readAll();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QNetworkReply::NetworkError error = reply->error();
        const QString error_text = reply->errorString();
        const bool no_releases = (status == 404);

        if (error != QNetworkReply::NoError && !no_releases)
        {
            setUpdateButtonBusy(false);
            showUpdateInfo(tr("Нет подключения к GitHub"),
                           tr("Не удалось проверить обновления: %1\n\n"
                              "Проверьте подключение к интернету и повторите попытку.")
                               .arg(error_text));
            return;
        }

        const QString current = cfg.value(QStringLiteral("current_version")).toString();

        if (no_releases)
        {
            // Релизов нет: показываем информацию о последнем коммите ветки
            QNetworkRequest creq(QUrl(QStringLiteral("https://api.github.com/repos/%1/commits/%2")
                                          .arg(repo, branch)));
            creq.setRawHeader("Accept", "application/vnd.github+json");
            creq.setRawHeader("User-Agent", "MAGISTRAL-launcher-updater");
            creq.setTransferTimeout(15000);

            QNetworkReply *creply = updateManager->get(creq);
            connect(creply, &QNetworkReply::finished, this, [this, creply, repo, branch, current]()
            {
                creply->deleteLater();
                const int cstatus = creply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
                const QByteArray cdata = creply->readAll();

                setUpdateButtonBusy(false);

                if (creply->error() != QNetworkReply::NoError && cstatus != 404)
                {
                    showUpdateInfo(tr("Нет подключения к GitHub"),
                                   tr("Не удалось проверить обновления: %1\n\n"
                                      "Проверьте подключение к интернету и повторите попытку.")
                                       .arg(creply->errorString()));
                    return;
                }

                const QJsonObject commit = QJsonDocument::fromJson(cdata).object();
                const QString sha = commit.value(QStringLiteral("sha")).toString();
                const QJsonObject info = commit.value(QStringLiteral("commit")).toObject();
                const QString message = info.value(QStringLiteral("message")).toString()
                                            .section(QLatin1Char('\n'), 0, 0);

                if (sha.isEmpty())
                {
                    showUpdateInfo(tr("Обновления не найдены"),
                                   tr("Релизы и коммиты в репозитории %1 не найдены. "
                                      "Установлена версия %2.")
                                       .arg(repo, current));
                    return;
                }

                showUpdateInfo(tr("Доступна новая сборка"),
                               tr("Релизов в репозитории пока нет, но ветка %1 обновлена.\n\n"
                                  "Последний коммит: %2\n%3\n\n"
                                  "Архив обновления появится после публикации релиза (.zip). "
                                  "Установлена версия %4.")
                                   .arg(branch, sha.left(7), message, current));
            });
            return;
        }

        const QJsonObject release = QJsonDocument::fromJson(data).object();
        const QString tag = release.value(QStringLiteral("tag_name")).toString();
        const QString name = release.value(QStringLiteral("name")).toString();
        const QString notes = release.value(QStringLiteral("body")).toString().trimmed();

        if (tag.isEmpty())
        {
            setUpdateButtonBusy(false);
            showUpdateInfo(tr("Обновления не найдены"),
                           tr("GitHub не вернул данные о последнем релизе. "
                              "Установлена версия %1.").arg(current));
            return;
        }

        if (!isNewerVersion(tag, current))
        {
            setUpdateButtonBusy(false);
            showUpdateInfo(tr("Установлена актуальная версия"),
                           tr("Версия %1 - последняя доступная. Обновление не требуется.")
                               .arg(current));
            return;
        }

        // Архив обновления: вложение релиза .zip
        QUrl asset_url;
        QString asset_name;
        QString asset_digest;
        const QJsonArray assets = release.value(QStringLiteral("assets")).toArray();
        for (const QJsonValue &value : assets)
        {
            const QJsonObject asset = value.toObject();
            const QString aname = asset.value(QStringLiteral("name")).toString();
            if (aname.endsWith(QStringLiteral(".zip"), Qt::CaseInsensitive))
            {
                asset_url = QUrl(asset.value(QStringLiteral("browser_download_url")).toString());
                asset_name = aname;
                asset_digest = asset.value(QStringLiteral("digest")).toString().trimmed();
                break;
            }
        }

        if (!asset_url.isValid())
        {
            setUpdateButtonBusy(false);
            showUpdateInfo(tr("Доступна новая версия"),
                           tr("Выпущена версия %1 (%2), но в релизе нет архива обновления "
                              "(.zip).\n\nУстановлена версия %3. Скачайте обновление вручную.")
                               .arg(tag, name.isEmpty() ? tr("без названия") : name, current));
            return;
        }

        // Без контрольной суммы установку обновления не начинаем: архив
        // должен быть проверен по digest (sha256) из релиза GitHub.
        if (asset_digest.isEmpty())
        {
            setUpdateButtonBusy(false);
            showUpdateInfo(tr("Не удалось проверить обновление"),
                           tr("В релизе %1 не указана контрольная сумма архива "
                              "(digest). Установка обновления отменена.").arg(tag));
            return;
        }

        // Загрузка архива во временный каталог
        const QString tmp_dir = QDir(QStandardPaths::writableLocation(QStandardPaths::TempLocation))
                                    .absoluteFilePath(QString::fromLatin1(UPDATE_TMP_SUBDIR));
        QDir().mkpath(tmp_dir);

        // Старые загрузки не нужны
        QDir old(tmp_dir);
        for (const QFileInfo &fi : old.entryInfoList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot))
        {
            if (fi.isDir())
            {
                QDir(fi.absoluteFilePath()).removeRecursively();
            }
            else
            {
                QFile::remove(fi.absoluteFilePath());
            }
        }

        const QString archive_path = QDir(tmp_dir).absoluteFilePath(
            asset_name.isEmpty() ? QStringLiteral("update.zip") : asset_name);

        QFile *archive = new QFile(archive_path, this);
        if (!archive->open(QIODevice::WriteOnly))
        {
            archive->deleteLater();
            setUpdateButtonBusy(false);
            showUpdateInfo(tr("Не удалось скачать обновление"),
                           tr("Нет доступа для записи во временный каталог %1.")
                               .arg(QDir::toNativeSeparators(tmp_dir)));
            return;
        }

        QNetworkRequest dreq(asset_url);
        dreq.setRawHeader("Accept", "application/octet-stream");
        dreq.setRawHeader("User-Agent", "MAGISTRAL-launcher-updater");
        dreq.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                          QNetworkRequest::NoLessSafeRedirectPolicy);
        dreq.setTransferTimeout(30000);

        QNetworkReply *download = updateManager->get(dreq);
        connect(download, &QNetworkReply::readyRead, this, [archive, download]()
        {
            archive->write(download->readAll());
        });
        connect(download, &QNetworkReply::downloadProgress, this, [this](qint64 received, qint64 total)
        {
            if (updateButton != nullptr && total > 0)
            {
                updateButton->setText(tr("Загрузка %1%").arg(received * 100 / total));
            }
        });

        connect(download, &QNetworkReply::finished, this,
                [this, download, archive, archive_path, tmp_dir, tag, name, notes, current, asset_digest]()
        {
            archive->write(download->readAll());
            archive->close();
            download->deleteLater();

            const bool ok = download->error() == QNetworkReply::NoError
                            && QFileInfo(archive_path).size() > 0;

            if (!ok)
            {
                archive->deleteLater();
                setUpdateButtonBusy(false);
                showUpdateInfo(tr("Не удалось скачать обновление"),
                               tr("Загрузка архива прервалась: %1\n\nПовторите попытку позже.")
                                   .arg(download->errorString()));
                return;
            }

            // Проверка целостности архива по SHA-256 из digest релиза.
            {
                QFile hash_file(archive_path);
                QString actual;
                if (hash_file.open(QIODevice::ReadOnly))
                {
                    QCryptographicHash sha(QCryptographicHash::Sha256);
                    sha.addData(&hash_file);
                    actual = QStringLiteral("sha256:") + QString::fromLatin1(sha.result().toHex());
                    hash_file.close();
                }
                const QString expected = asset_digest.trimmed();
                if (actual.isEmpty() || actual.compare(expected, Qt::CaseInsensitive) != 0)
                {
                    archive->deleteLater();
                    setUpdateButtonBusy(false);
                    showUpdateInfo(tr("Обновление повреждено"),
                                   tr("Контрольная сумма архива не совпадает с указанной "
                                      "в релизе.\nОжидалось: %1\nПолучено: %2\n\n"
                                      "Установка отменена.").arg(expected, actual));
                    return;
                }
            }

            // Распаковка архива обновления
            const QString extract_dir = QDir(tmp_dir).absoluteFilePath(QStringLiteral("extract"));
            QDir(extract_dir).removeRecursively();
            QDir().mkpath(extract_dir);

            // Асинхронная распаковка: QProcess + локальный QEventLoop, чтобы
            // UI-поток продолжал обрабатывать события (без waitForFinished).
            QProcess unzip;
            configureQuietProcess(unzip);
            unzip.setProgram(QStringLiteral("tar"));
            unzip.setArguments(QStringList() << QStringLiteral("-xf") << archive_path
                                             << QStringLiteral("-C") << extract_dir);
            QEventLoop extract_loop;
            QTimer extract_timer;
            extract_timer.setSingleShot(true);
            bool extract_timed_out = false;
            connect(&unzip, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished),
                    &extract_loop, &QEventLoop::quit);
            connect(&unzip, &QProcess::errorOccurred, &extract_loop,
                    [&extract_loop](QProcess::ProcessError) { extract_loop.quit(); });
            connect(&extract_timer, &QTimer::timeout, &extract_loop,
                    [&]() { extract_timed_out = true; unzip.kill(); extract_loop.quit(); });
            extract_timer.start(120000);
            unzip.start();
            extract_loop.exec();
            const bool unzipped = !extract_timed_out
                                  && unzip.exitStatus() == QProcess::NormalExit
                                  && unzip.exitCode() == 0;

            archive->deleteLater();

            if (!unzipped)
            {
                setUpdateButtonBusy(false);
                showUpdateInfo(tr("Не удалось распаковать обновление"),
                               tr("Архив %1 повреждён или не является ZIP-архивом. "
                                  "Скачайте обновление вручную.")
                                   .arg(QFileInfo(archive_path).fileName()));
                return;
            }

            // deploy рядом с launcher.exe (deploy\bin -> deploy)
            const QString deploy_dir = QDir::cleanPath(
                QCoreApplication::applicationDirPath() + QStringLiteral("/.."));
            const QString root = findUpdateRoot(extract_dir);

            QString error;
            const int copied = copyUpdateOverDeploy(root, deploy_dir, error);

            QDir(extract_dir).removeRecursively();

            if (copied < 0)
            {
                setUpdateButtonBusy(false);
                showUpdateInfo(tr("Не удалось установить обновление"),
                               tr("%1\n\nЗакройте запущенные процессы игры и повторите попытку.")
                                   .arg(error));
                return;
            }

            // Установленная версия фиксируется в настройках
            QJsonObject cfg;
            loadUpdateConfig(cfg);
            cfg.insert(QStringLiteral("current_version"), tag);
            saveUpdateConfig(cfg);

            setUpdateButtonBusy(false);

            QString text = tr("Версия %1 установлена (файлов обновлено: %2).\n\n"
                              "Перезапустить лаунчер сейчас?")
                               .arg(tag)
                               .arg(copied);
            if (!notes.isEmpty())
            {
                text += QStringLiteral("\n\n") + tr("Что нового:\n%1")
                                                   .arg(notes.left(800));
            }
            Q_UNUSED(name);

            if (showUpdateRestartPrompt(text))
            {
                const QString launcher_path = QDir::cleanPath(QCoreApplication::applicationFilePath());
                const QString staged_path = launcher_path + QStringLiteral(".new");
                if (QFileInfo::exists(staged_path))
                {
                    // Запущенный launcher.exe занят: после выхода подменяем его
                    // отложенным cmd-скриптом и запускаем новую версию.
                    const QString launcher_args =
                        QCoreApplication::arguments().mid(1).join(QLatin1Char(' '));
                    const QString cmd = QStringLiteral(
                        "timeout /t 2 /nobreak >nul & move /Y \"%1\" \"%2\" & start \"\" \"%2\" %3")
                        .arg(QDir::toNativeSeparators(staged_path),
                             QDir::toNativeSeparators(launcher_path),
                             launcher_args);
                    // cmd.exe скрыто: без окна консоли (CREATE_NO_WINDOW + SW_HIDE)
                    QProcess deploy_cmd;
                    configureQuietProcess(deploy_cmd);
                    deploy_cmd.setProgram(QStringLiteral("cmd.exe"));
                    deploy_cmd.setArguments(QStringList() << QStringLiteral("/C") << cmd);
                    deploy_cmd.startDetached();
                }
                else
                {
                    QProcess restart;
                    configureQuietProcess(restart);
                    restart.setProgram(QCoreApplication::applicationFilePath());
                    restart.setArguments(QCoreApplication::arguments().mid(1));
                    restart.startDetached();
                }
                QCoreApplication::quit();
            }
        });
    });
}

//------------------------------------------------------------------------------
// Предложение перезапустить лаунчер после установки обновления:
// тёмная карточка MAGISTRAL с кнопками «Перезапустить» и «Позже».
//------------------------------------------------------------------------------
bool MainWindow::showUpdateRestartPrompt(const QString &text)
{
    QDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("MAGISTRAL"));
    dialog.setMinimumWidth(460);
    dialog.setStyleSheet(QStringLiteral(
        "QDialog{background-color:#0E1014;}"
        "QLabel#updateTitle{color:#C9D1DC;font-size:16px;font-weight:bold;"
        " letter-spacing:1px;}"
        "QLabel#updateText{color:#E6E9EF;font-size:14px;}"
        "QPushButton{background-color:#1B2028;color:#FFFFFF;border:1px solid #2B323E;"
        " border-radius:8px;padding:9px 24px;font-size:14px;font-weight:bold;}"
        "QPushButton:hover{background-color:#20262F;border:1px solid #E2231A;}"
        "QPushButton:pressed{background-color:#151A21;}"
        "QPushButton#updatePrimary{background-color:#E2231A;border:0;}"
        "QPushButton#updatePrimary:hover{background-color:#F23A31;}"
        "QPushButton#updatePrimary:pressed{background-color:#B71B14;}"));

    auto *layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(22, 20, 22, 18);
    layout->setSpacing(14);

    auto *caption = new QLabel(tr("Обновление установлено"), &dialog);
    caption->setObjectName(QStringLiteral("updateTitle"));
    layout->addWidget(caption);

    auto *body = new QLabel(text, &dialog);
    body->setObjectName(QStringLiteral("updateText"));
    body->setWordWrap(true);
    body->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(body);

    auto *buttons = new QHBoxLayout();
    buttons->addStretch(1);
    auto *later = new QPushButton(tr("Позже"), &dialog);
    later->setCursor(Qt::PointingHandCursor);
    connect(later, &QPushButton::clicked, &dialog, &QDialog::reject);
    buttons->addWidget(later);

    auto *restart = new QPushButton(tr("Перезапустить"), &dialog);
    restart->setObjectName(QStringLiteral("updatePrimary"));
    restart->setCursor(Qt::PointingHandCursor);
    restart->setDefault(true);
    connect(restart, &QPushButton::clicked, &dialog, &QDialog::accept);
    buttons->addWidget(restart);
    layout->addLayout(buttons);

    return dialog.exec() == QDialog::Accepted;
}
