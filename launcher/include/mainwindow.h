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

#ifndef     MAINWINDOW_H
#define     MAINWINDOW_H

#include    <QMainWindow>
#include    <QIcon>
#include    <QToolBox>
#include    <QProcess>
#include    <QTimer>
#include    <QJsonObject>
#include    <QPixmap>

class QNetworkAccessManager;
class QPushButton;
class QFrame;
class QLabel;

#include    <train-info.h>
#include    <route-info.h>
#include    <active-train.h>
#include    <server_info.h>
#include    <gpu-info.h>
#include    <CfgEditor.h>

#include    "graphsettingswindow.h"
#include    "winver.h"

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
namespace Ui
{
    class MainWindow;
}

class QLabel;
class QProgressBar;
class QToolButton;

/*!
 * \brief Арочная фотокарточка звания машиниста
 *
 * Верх фото закруглён полукругом (радиус = половина ширины), нижние углы -
 * мягкий радиус 8 px. Закрытое звание рисуется затемнённым и обесцвеченным
 * с тонкой серой рамкой, открытое - ярким с фирменной красной рамкой #E2231A.
 */
class RankPhotoCard : public QWidget
{
    Q_OBJECT

public:

    explicit RankPhotoCard(int index, QWidget *parent = nullptr);

    /// Фото звания (пустое - рисуется тёмная заглушка со звездой)
    void setPhoto(const QPixmap &photo);

    /// Звание открыто: яркое фото и красная рамка (иначе - блокировка)
    void setUnlocked(bool unlocked);

    bool isUnlocked() const;

    QSize sizeHint() const override;

signals:

    /// Клик по карточке (индекс звания: 0 - 3 класс, 1 - 2 класс, 2 - 1 класс)
    void clicked(int index);

protected:

    void paintEvent(QPaintEvent *event) override;

    void mouseReleaseEvent(QMouseEvent *event) override;

private:

    int     index = 0;
    QPixmap photo;
    bool    unlocked = false;
};

/*!
 * \class
 * \brief Main window class
 */
//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
class MainWindow : public QMainWindow
{
    Q_OBJECT

public:

    /// Constructor
    explicit MainWindow(QWidget *parent = nullptr);

    /// Destructor
    ~MainWindow();

private:

    /// Selected route directory name
    QString         selectedRouteDirName;
    /// SElected train config
    QString         selectedTrain;

    Ui::MainWindow  *ui;
    QToolBox *tbActiveTrains;
    int selected_route_idx = -1;

    int selected_scenario_idx = -1;

    /// Info about installed trains
    std::vector<train_info_t>   trains_info;
    /// Info about installed routes
    std::vector<route_info_t>   routes_info;

    /// Info about trajectories in current selected route
    std::vector<trajectory_info_t>  *trajectrories;
    /// Info about waypoints in current selected route
    std::vector<train_position_t>   *fwd_train_positions;
    /// Info about waypoints in current selected route
    std::vector<train_position_t>   *bwd_train_positions;

    std::vector<active_train_t> active_trains;

    /// Simulation process
    QProcess        simulatorProc;
    /// Visaulization process
    QProcess        viewerProc;
    /// Dispatcher map process
    QProcess        mapProc;
    /// Local dispatcher voice service (deploy\ai\radio_dsp.py)
    QProcess        radioProc;
    /// Фоновый разбор рейса ИИ-инструктором (deploy\ai\instructor.py)
    QProcess        instructorProc;

    /// Каталог обмена рации - <deploy>\ai рядом с radio_dsp.py
    QString         radioAIDir() const;

    /// Параметры скрытого запуска Python-сервиса ДСП (без окна консоли)
    void setupRadioProcess();

    /// Запустить локальный голосовой сервис дежурного (тихо, в фоне).
    /// Возвращает pid запущенного процесса (0 - не запущен).
    qint64 startRadioService();

    /// Сервис уже работает? (radio_dsp.pid указывает на живой python.exe)
    bool isRadioServiceRunning() const;

    /// Корректно завершить сервис дежурного
    void stopRadioService();

    // --- Профиль курсанта: ИИ-инструктор (deploy\ai\instructor.py) ---------

    /// Контекст сессии рейса для инструктора (deploy\ai\trip_session.json):
    /// сценарий и локомотив, которые лаунчер запустил
    void writeTripSessionStart(const QString &scenario);

    /// Последний прочитанный журнал профиля (его записи показывает карточка
    /// протокола при выборе рейса в журнале)
    QJsonObject profileHistory;

    /// Обновить карточку курсанта, последний протокол и журнал рейсов из
    /// deploy\ai\profile_history.json
    void refreshProfile();

    /// Показать полный разбор ИИ-инструктора по выбранному рейсу журнала:
    /// собирает HTML (оценка, бейджи, разделы) и открывает модальное окно
    void showProfileReport(const QJsonObject &trip);

    /// Модальное окно полного разбора ИИ-инструктора (тёмная карточка
    /// MAGISTRAL, RichText и кнопка «Закрыть»)
    void showProfileReportDialog(const QString &html, const QString &when_text);

    /// Баннер сайта magistral-project.ru: путь к site_banner.png рядом с
    /// launcher.exe (deploy\bin) или в deploy
    QString profileSiteBannerPath() const;

    /// Загрузить баннер сайта при старте лаунчера (нет файла - заглушка)
    void loadProfileSiteBanner();

    /// Открыть сайт magistral-project.ru в браузере пользователя
    void openProfileSite();

    /// Картинка баннера сайта (пустая - рисуется тёмная заглушка)
    QPixmap profileSiteBanner;

    /// Карточка рейса в «Истории выездов» (QPushButton-плашка): маршрут,
    /// локомотив, дата, накат, скорость и бейдж оценки; клик открывает протокол
    QWidget *buildTripCard(const QJsonObject &trip, int row);

    /// KPI-карточки под верхним блоком: накат, рейсы, средний балл, рейсы
    /// без срывов ЭПК (clean_epk - количество таких рейсов)
    void paintProfileKpi(int clean_epk, int trips_total);

    /// Лестница карьеры в карточке курсанта: арочные фотокарточки званий,
    /// полоска прогресса разблокировки и индекс текущего звания в списке
    /// instructor.py (0 - Машинист без класса)
    void paintProfileCareer(int rank_idx);

    /// Вкладка «Профиль»: скрыть старую лестницу карьеры и вставить ряд из
    /// трёх арочных фотокарточек званий с полоской прогресса
    void setupProfileTab();

    // --- Автообновление лаунчера с GitHub ---------------------------------

    /// Кнопка «Обновить» строго слева от «Запуск» в нижней панели
    QPushButton *updateButton = nullptr;

    /// Путь к deploy\bin\update_config.json (настройка репозитория и версии)
    QString updateConfigPath() const;

    /// Прочитать update_config.json; если файла нет - создать с настройками
    /// по умолчанию (owner/magistral-rrs, main, 1.0.0)
    bool loadUpdateConfig(QJsonObject &cfg);

    /// Записать update_config.json атомарно (QSaveFile)
    bool saveUpdateConfig(const QJsonObject &cfg);

    /// Создать кнопку «Обновить», вставить её слева от «Запуск»
    void setupNavigation();
    void setupUpdateButton();

    /// Привести «Запуск» к тому же объёму, высоте и скруглению, что у
    /// «Обновить» (фиксированные 240x46, QSS с height/min/max-height и
    /// border-radius 8 px)
    void setupStartButton();

    /// Карточка «В этот день» слева от «Обновить»: дата и событие из
    /// deploy\bin\rail_events.txt
    QFrame *railEventsCard = nullptr;
    QLabel *railEventsDate = nullptr;
    QLabel *railEventsText = nullptr;

    /// Создать карточку «В этот день» (QFrame той же высоты, что кнопки)
    void setupRailEventsCard();

    /// Путь к rail_events.txt рядом с launcher.exe (deploy\bin)
    QString railEventsPath() const;

    /// Прочитать rail_events.txt как UTF-8 (BOM отбрасывается); нет файла -
    /// создать его с примером на текущую дату
    QString readRailEventsFile() const;

    /// Текст события на текущую дату из содержимого rail_events.txt
    /// (форматы «ДД.ММ - Текст» и «ДД.ММ.ГГГГ - Текст»)
    QString railEventForToday(const QString &text) const;

    /// Обновить текст карточки «В этот день» по текущей дате
    void refreshRailEventsCard();

    /// Выровнять нижнюю панель по вертикальным границам трёх верхних
    /// колонок: карточка - под «Маршрут + Поезд» (2 части), кнопки
    /// «Обновить» и «Запуск» - под «Сценарий» (по 1 части)
    void alignActionRowToColumns();

    /// Переключить вид кнопки: «Обновить» / «Проверка...» (клик блокируется)
    void setUpdateButtonBusy(bool busy);

    /// Аккуратное информационное окно о результате проверки обновления
    void showUpdateInfo(const QString &title, const QString &text);

    /// Предложение перезапустить лаунчер после установки обновления
    /// (true - пользователь выбрал «Перезапустить»)
    bool showUpdateRestartPrompt(const QString &text);

    /// Сеть для запросов к GitHub API
    QNetworkAccessManager *updateManager = nullptr;

    /// Репозиторий ещё не настроен (owner/magistral-rrs) - проверять нечего
    bool updateRepoUnconfigured = false;

    /// Загрузка архива обновления уже идёт: повторный клик игнорируется
    bool updateBusy = false;

    /// Сравнение версий вида 1.2.3: true, если candidate новее current
    static bool isNewerVersion(const QString &candidate, const QString &current);

    /// Путь к фото звания машинист<N>.png: сначала deploy\bin\assets рядом с
    /// launcher.exe, затем обновлённый файл на Рабочем столе пользователя
    QString rankPhotoPath(int photo) const;

    /// Фотокарточки погонов званий (3 класс, 2 класс, 1 класс)
    RankPhotoCard *rankPhotos[3] = { nullptr, nullptr, nullptr };
    /// Карточки-контейнеры званий с фоном, рамкой и внутренними отступами
    QFrame *rankCards[3] = { nullptr, nullptr, nullptr };
    /// Подписи званий под фотокарточками
    QLabel *rankNames[3] = { nullptr, nullptr, nullptr };
    /// Статус звания под фотокарточкой: ОТКРЫТО / ЗАКРЫТО
    QLabel *rankStates[3] = { nullptr, nullptr, nullptr };
    /// Полоска прогресса разблокировки званий
    QProgressBar *rankProgress = nullptr;
    QLabel *profileExpLabel = nullptr;
    QLabel *profileExpProgressLabel = nullptr;
    QProgressBar *profileExpProgress = nullptr;


    /// Имя и Фамилия курсанта в шапке удостоверения: по умолчанию Иван Петров,
    /// читается из driver_name в profile_history.json, затем из QSettings
    QString profileDriverName() const;

    /// Открыть окно ввода Имени и Фамилии (клик по заголовку или карандашу)
    /// и сохранить их в profile_history.json (driver_name) и QSettings
    void editProfileDriverName();

    /// Показать Имя и Фамилию в красном заголовке и актуализировать значок
    void paintProfileHeader();

    /// Карандаш ✎ справа от Имени и Фамилии (создаётся кодом)
    void setupRankNameEdit();

    /// Небольшая кнопка-карандаш рядом с Именем и Фамилией
    QToolButton *rankNameEdit = nullptr;

    QWidget *vkLinkWidget = nullptr;
    QLabel *vkLinkStatus = nullptr;
    QPushButton *vkLinkButton = nullptr;
    bool startupAuthActive = false;
    QTimer vkLinkTimer;
    void setupVkLink();
    void refreshVkLink();
    void syncVkLinkState();
    void startVkBotAndCreateCode();
    void unlinkVkProfile();
    QString vkLinkStatePath() const;
    bool readVkLinkState(QJsonObject &state) const;
    bool writeVkLinkState(const QJsonObject &state) const;
    bool startVkBot() const;
    /// Автоматически запустить VK-бота, если профиль привязан и есть токен
    void ensureVkBotStarted();
    /// VK-бот уже запускался в этой сессии лаунчера
    bool vkBotAutoStartTried = false;
    QString vkObservedLink;

    QWidget *authOverlay = nullptr;
    QLabel *authTitle = nullptr;
    QLabel *authMessage = nullptr;
    QLabel *authCode = nullptr;
    QPushButton *authVkButton = nullptr;
    QPushButton *authCopyButton = nullptr;
    QPushButton *authOfflineButton = nullptr;
    void setupStartupAuth();
    void refreshStartupAuth();
    bool isVkLinked(const QJsonObject &state) const;
    bool vkLastLinked = false;
    bool vkLastLinkedKnown = false;

    /// Текущее звание по разблокированным погонам:
    /// 0 - без класса, 1 - 3 класс, 2 - 2 класс, 3 - 1 класс
    int profileRankLevel() const;

    /// Разобрать последний рейс ИИ-инструктором и обновить вкладку.
    /// show_tab - открыть вкладку «Профиль» после разбора.
    void runInstructor(bool show_tab);

    /// Запустить разбор последнего рейса ИИ-инструктором (тихий фоновый
    /// процесс instructorProc); результат записывает сам скрипт
    void startInstructorProcess();

    /// Разбор рейса запрошен, но фоновый процесс ещё не завершился
    bool instructorPending = false;

    /// Имя, введённое во время работы инструктора: записывается в журнал
    /// сразу после завершения фонового разбора (иначе он был бы перезаписан)
    QString pendingDriverName;

    bool is_start_button_to_stop_server;
    int new_added_start_config_idx = -1;

    static const   QString STARTUP_SCN_SUBDIR;

    QString settings_path;
    /// Путь к settings.xml (настройки viewer/графики). Отдельно от
    /// settings_path, куда loadConfig() кладёт launcher.xml.
    QString graphics_settings_path;
    /// Защищает загрузку/применение виджетов от автоматической записи в XML.
    bool graphicsSettingsLoading = false;
    /// Сохранить текущее состояние вкладки «Настройки» в settings.xml.
    void saveGraphicsSettingsFromUi();
    /// Привести загруженные/отсутствующие параметры к рабочим значениям.
    void normalizeGraphicsSettings();

    /// Сохранённое состояние галочки «Открывать карту диспетчера при запуске».
    /// Сюда пишет applyGraphSettings() при нажатии «Применить», отсюда читают
    /// updateGraphSettings() и запуск рейса. Пока настройки ни разу не
    /// применялись (fd_list пуст), значение берётся из settings.xml.
    bool start_route_map_enabled = false;
    QString saved_servers_path;

    QMap<QString, server_info_t> saved_servers;

    QIcon icon_ok = QIcon(QString(":/images/images/1_ok.png"));
    QIcon icon_cancel = QIcon(QString(":/images/images/2_cancel.png"));
    QIcon icon_warn = QIcon(QString(":/images/images/3_warn.png"));


    /// Launcer initialization
    void init();

    /// Loading of routes list
    void loadRoutesList(const std::string &routesDir);

    /// Loading of trains list
    void loadTrainsList(const std::string &trainsDir);

    /// Loading of servers list
    void loadServersList(const std::string &cfgDir);

    /// Loading of trajectories list at current selected route
    void loadTrajectories(route_info_t &route_info);

    /// Loading of waypoints list at current selected route
    void loadTrainPositions(route_info_t &route_info);

    /// Loading of waypoints list at current selected route
    void loadScenarios(route_info_t &route_info);

    /// Load scenario description
    QString loadScenarioDescription(QString path);

    /// Clear all trains and their waypoints
    void clearActiveTrainsList();

    /// Load route's last list with trains and their waypoints
    void loadActiveTrainsList();

    /// Save servers list
    void saveServersList();

    /// Start simulation
    void startSimulator();

    /// Start viewer
    void startViewer(bool local = true);

    /// Start dispatcher map
    void startMap(bool local = true);

    /// Открывать диспетчерскую карту при старте сеанса (settings.xml,
    /// Viewer/StartWithRouteMap). По умолчанию false — открывается только viewer.
    bool isStartRouteMapEnabled() const;

    /// Load settings
    void loadConfig();

    /// Load GUI settings
    void loadSettingsGUI();

    /// Apply new graph settings
    //void applyGraphSettings(FieldsDataList &fd_list, Ui::MainWindow *ui);

    /// Save graph settings to file
    //void saveGraphSettings(FieldsDataList &fd_list);

    /// Генерация Lua-кода установки поезда
    QStringList createLuaSetTrain(size_t idx, const active_train_t &at);

    /// Генерация кода сценария
    QStringList createTmpScenarioCode(const std::vector<active_train_t> &active_trains);

    /// Создание фалй сценария на основе ручной расстановки в лаунчере
    void createScenario(const QString &route_name,
                        const QStringList &scnCode,
                        const QString &scenario_name = STARTUP_SCN_SUBDIR);

    /// Перезагрузка списка сценариев в интерфейс
    void reloadScenariosList();

    void showTrainsConfigTip();

    QLabel *trainsConfigTip = nullptr;

    void hideTrainsConfigsTip();

    std::vector<gpu_info_t> gpus_info;

    void gpuDiagnostics();

    bool start_viewer_allowed = false;


    [[maybe_unused]] RequireWindowsVersion winver;


    void createToolsMenu();

    std::vector<QProcess *> toolProcs;

    QMainWindow *helpWindow = new QMainWindow(nullptr);

    void centerWindow(QWidget* window);

    /// Все-таки сохраняемые опции из данного окна
    [[maybe_unused]] FieldsDataList fd_options;

    [[maybe_unused]] static const   QString AUTO_START_VIEWER;
    [[maybe_unused]] static const   QString AUTO_START_ROUTE_MAP;

    void updateOptions(FieldsDataList &fd_options);

    void applyOptions(FieldsDataList &fd_options, Ui::MainWindow *ui);

    void saveOptions(const FieldsDataList &fd_options) const;

    void closeEvent(QCloseEvent *event) override;

    [[maybe_unused]] const int PROC_WAIT_TIMEOUT = 1000;

    bool terminateProcess(QProcess *proc) const;

private slots:

    void slotRouteSelection();

    void slotTrainSelection();

    void slotAddActiveTrain();

    void slotDeleteActiveTrain();    

    void slotTrainConfigChanged();

    void slotUpdateActiveTrains(bool reset_start_config = true);




    void slotStartServerPressed();



    void slotSimulatorStarted();

    void slotViewerStarted();

    void slotMapStarted();

    void slotConnectViewerPressed();

    void slotConnectMapPressed();

    void slotSimulatorFinished(int exitCode, QProcess::ExitStatus exitStatus);

    void slotViewerFinished(int exitCode, QProcess::ExitStatus exitStatus);

    void slotMapFinished(int exitCode, QProcess::ExitStatus exitStatus);

    /// Вкладка «Профиль»: клик по карточке рейса открывает разбор рейса
    void slotProfileJournalSelected();

    /// Кнопка «Обновить»: проверка обновлений лаунчера на GitHub
    void slotCheckUpdates();

    /// Фоновый разбор рейса ИИ-инструктором завершён
    void slotInstructorFinished(int exitCode, QProcess::ExitStatus exitStatus);

    void slotAdditionalProcFinished(int exitCode, QProcess::ExitStatus exitStatus);

    void slotSelectSavedServer(int idx);

    void slotChangedServerSettings();

    void slotSaveServer();

    void slotOnScenarioSelection(int cur_idx);

    /// Вписывает фото состава в свободную область карточки
    void updateTrainPhoto();

    void resizeEvent(QResizeEvent *event) override;

    void showEvent(QShowEvent *event) override;

    /// Баннер сайта: отрисовка картинки/заглушки и клик в любом месте
    bool eventFilter(QObject *watched, QEvent *event) override;

    /// Полоска прогресса званий: разделители на три сегмента (33.3 / 66.6%)
    void paintRankProgressBar();

    void slotSaveTrainsConfigAsScenario();

private:

    // --- настройки графики (вкладка «Настройки») ---------------------------
    GraphSettingsWindow *settingsWindow = nullptr;

    gpus_info_list_t settings_gpus;

    int current_gpu_idx = -1;

    FieldsDataList fd_list;

    static const   QString WIDTH;
    static const   QString HEIGHT;
    static const   QString FULLSCREEN;
    static const   QString FOV_Y;
    static const   QString ZNEAR;
    static const   QString ZFAR;
    static const   QString SCREEN_NUM;
    static const   QString WIN_DECOR;
    static const   QString DOUBLE_BUFF;
    static const   QString VSYNC;
    static const   QString NOTIFY_LEVEL;
    static const   QString VIEW_DIST;
    static const   QString MAX_FPS;
    static const   QString PHYSICAL_DEVICE;
    static const   QString PHYSICAL_DEVICE_VENDOR_ID;
    static const   QString PHYSICAL_DEVICE_DEVICE_ID;
    static const   QString SAMPLES;
    static const   QString DEPTH_FORMAT;
    static const   QString SHADOW;
    static const   QString SHADOWS_PRESET;
    static const   QString SHADOW_DISTANCE;
    static const   QString SHADOW_CASCADE;
    static const   QString SHADOW_RESOLUTION;
    /// Настройка «Открывать диспетчерскую карту» при старте сеанса
    static const   QString START_WITH_ROUTE_MAP;

    struct ShadowsPreset
    {
        size_t  resolution_idx = 0;
        int     cascades = 1;
        int     distanse = 20;
    };

    std::vector<uint32_t> shadowMapResolution = {1024, 2048, 4096};

    std::vector<ShadowsPreset> shadowsPresets = {
        {0, 1, 30},
        {1, 2, 80},
        {2, 3, 150},
        {2, 4, 300}
    };

    void setGraphicsWidgets();

    void setSettingsGPU(const gpus_info_list_t &gpus_info);

    void loadGraphicsSettings(QString file_name);

    void updateGraphSettings(FieldsDataList &fd_list,
                             Ui::SettingsWidgets *settings_ui);

    void applyGraphSettings(FieldsDataList &fd_list,
                            Ui::SettingsWidgets *settings_ui);

    void saveGraphSettings(FieldsDataList &fd_list);

    void setDefaultSettingsForChangedGPU(int gpu_idx);

    void ulockShadowsSettings(Ui::SettingsWidgets *settings_ui, bool lock);

    void showSettingsTab();

    void slotApplyGraphSettings();

    void slotCancelGraphSettings();
};

#endif // MAINWINDOW_H
