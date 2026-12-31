#include    "tu10-head.h"
#include    "CfgReader.h"
#include    "physics.h"
#include    "filesystem.h"
#include    <Journal.h>

#include    <QFileInfo>
#include    <QRandomGenerator>

#include    <core/get_module.h>
#include    <core/load_module.h>

#include    <QDir>
#include    <QFile>
#include    <QDateTime>
#include    <QThread>
#include    <QJsonObject>
#include    <QJsonDocument>
#include    <QJsonArray>
#include    <QSaveFile>
#include    <QMutex>
#include    <QMutexLocker>
#include    <QtConcurrent/QtConcurrentRun>
#include    <QProcessEnvironment>
#include    <QNetworkAccessManager>
#include    <QNetworkReply>
#include    <QNetworkRequest>
#include    <QEventLoop>
#include    <QTimer>
#include    <QStandardPaths>
#include    <QJsonParseError>

//------------------------------------------------------------------------------
// Пороги телеметрии рейса для ИИ-инструктора (см. stepTripTelemetry).
// Допустимые и резкие значения выбраны по ПТЭ и «Инструкции по эксплуатации
// КЛУБ-У»; совпадают с критериями оценки deploy\ai\instructor.py.
//------------------------------------------------------------------------------
/// Замедление (м/с^2), выше которого торможение считается резким (~3,2 км/ч/с)
static const double TRIP_HARSH_DECEL_MS2   = 0.9;
/// Тормозная сила (доля от максимальной), выше которой торможение резкое
static const double TRIP_HARSH_BRAKE_FORCE = 0.55;

namespace
{
#ifdef Q_OS_WIN
typedef void *OllamaHandle;
typedef unsigned long OllamaDword;
typedef int OllamaBool;
struct OllamaStartupInfoW
{
    OllamaDword cb;
    wchar_t *lpReserved, *lpDesktop, *lpTitle;
    OllamaDword dwX, dwY, dwXSize, dwYSize, dwXCountChars, dwYCountChars, dwFillAttribute, dwFlags;
    unsigned short wShowWindow, cbReserved2;
    unsigned char *lpReserved2;
    OllamaHandle hStdInput, hStdOutput, hStdError;
};
struct OllamaProcessInformation { OllamaHandle hProcess; OllamaHandle hThread; OllamaDword dwProcessId; OllamaDword dwThreadId; };
extern "C" __declspec(dllimport) OllamaBool __stdcall CreateProcessW(
    const wchar_t *, wchar_t *, void *, void *, OllamaBool, OllamaDword, void *, const wchar_t *,
    OllamaStartupInfoW *, OllamaProcessInformation *);
extern "C" __declspec(dllimport) OllamaBool __stdcall CloseHandle(OllamaHandle);
static bool ollamaCreateProcess(const wchar_t *app, wchar_t *command, const wchar_t *cwd,
                                OllamaProcessInformation *process)
{
    OllamaStartupInfoW startup{};
    startup.cb = sizeof(startup);
    return CreateProcessW(app, command, nullptr, nullptr, 0, 0x08000000 | 0x00000008,
                          nullptr, cwd, &startup, process) != 0;
}
#endif
QMutex ollamaWarmupMutex;
bool ollamaWarmupStarted = false;

QByteArray ollamaHttp(const QUrl &url, const QByteArray &payload, int timeoutMs,
                      int *status = nullptr)
{
    QNetworkAccessManager manager;
    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json; charset=utf-8"));
    QNetworkReply *reply = payload.isEmpty()
        ? manager.get(request) : manager.post(request, payload);
    QEventLoop loop;
    QTimer timer;
    timer.setSingleShot(true);
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    QObject::connect(&timer, &QTimer::timeout, &loop, &QEventLoop::quit);
    timer.start(timeoutMs);
    loop.exec();
    if (status) *status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const QByteArray bytes = timer.isActive() ? reply->readAll() : QByteArray();
    if (!timer.isActive()) reply->abort();
    reply->deleteLater();
    return bytes;
}

QString chooseOllamaModel(const QJsonArray &models)
{
    QStringList names;
    for (const QJsonValue &value : models)
        if (value.isObject()) {
            const QString name = value.toObject().value(QStringLiteral("name")).toString();
            if (!name.isEmpty()) names << name;
        }
    const QString requested = qEnvironmentVariable("MAGISTRAL_LLM_MODEL", "qwen2.5:3b").trimmed();
    if (names.contains(requested)) return requested;
    for (const QString &name : names)
        if (name.contains(QStringLiteral("qwen"), Qt::CaseInsensitive)) return name;
    return names.isEmpty() ? QString() : names.first();
}

void warmupOllama()
{
    const QUrl tagsUrl(QStringLiteral("http://127.0.0.1:11434/api/tags"));
    QByteArray tags;
    int status = 0;
    bool ready = false;
    for (int attempt = 0; attempt < 30; ++attempt)
    {
        tags = ollamaHttp(tagsUrl, {}, 150);
        QJsonParseError error;
        const QJsonDocument doc = QJsonDocument::fromJson(tags, &error);
        if (error.error == QJsonParseError::NoError && doc.isObject() &&
            doc.object().value(QStringLiteral("models")).isArray()) {
            ready = true;
            break;
        }
        if (attempt == 0) {
            QString executable = QStandardPaths::findExecutable(QStringLiteral("ollama"));
            if (executable.isEmpty()) {
                const QString local = qEnvironmentVariable("LOCALAPPDATA");
                if (!local.isEmpty()) executable = QDir(local).filePath(QStringLiteral("Programs/Ollama/ollama.exe"));
            }
            if (!executable.isEmpty() && QFileInfo::exists(executable)) {
                QString fullPath = QDir::toNativeSeparators(executable);
                QString command = QStringLiteral("\"") + fullPath + QStringLiteral("\" serve");
                OllamaStartupInfoW startup{};
                startup.cb = sizeof(startup);
                OllamaProcessInformation process{};
                std::wstring writable = command.toStdWString();
                if (ollamaCreateProcess(fullPath.toStdWString().c_str(), writable.data(),
                                        QFileInfo(fullPath).absolutePath().toStdWString().c_str(),
                                        &process)) {
                    CloseHandle(process.hThread);
                    CloseHandle(process.hProcess);
                }
            }
        }
        QThread::msleep(350);
    }
    if (!ready) {
        Journal::instance()->warning(QString::fromUtf8("Tu10Head РАЦИЯ: Ollama недоступна; голосовой сервис продолжит работу по правилам"));
        return;
    }
    const QJsonDocument tagsDoc = QJsonDocument::fromJson(tags);
    const QString model = chooseOllamaModel(tagsDoc.object().value(QStringLiteral("models")).toArray());
    if (model.isEmpty()) {
        Journal::instance()->warning(QString::fromUtf8("Tu10Head РАЦИЯ: Ollama запущена, локальные модели не найдены"));
        return;
    }
    QJsonObject request{{QStringLiteral("model"), model},
                        {QStringLiteral("prompt"), QStringLiteral("Ответь одним словом: готово")},
                        {QStringLiteral("stream"), false},
                        {QStringLiteral("keep_alive"), QStringLiteral("30m")},
                        {QStringLiteral("options"), QJsonObject{{QStringLiteral("num_predict"), 2}}}};
    const QByteArray response = ollamaHttp(QUrl(QStringLiteral("http://127.0.0.1:11434/api/generate")),
                                            QJsonDocument(request).toJson(QJsonDocument::Compact), 45000, &status);
    const QJsonDocument parsed = QJsonDocument::fromJson(response);
    const QString state = status == 200 && parsed.isObject() &&
                          !parsed.object().value(QStringLiteral("response")).toString().isEmpty()
        ? QStringLiteral("готова, модель %1 прогрета").arg(model)
        : QStringLiteral("Ollama доступна, прогрев модели %1 не удался; будет fallback").arg(model);
    Journal::instance()->info(QString::fromUtf8("Tu10Head РАЦИЯ: %1").arg(state));
}

void startOllamaWarmup()
{
    QMutexLocker lock(&ollamaWarmupMutex);
    if (ollamaWarmupStarted) return;
    ollamaWarmupStarted = true;
    const auto future = QtConcurrent::run([] { warmupOllama(); });
    Q_UNUSED(future);
}
}

//------------------------------------------------------------------------------
// Контроллер машиниста ТУ10: упрощённая шкала из 7 положений.
//   Зона тяги «ХОД» - 3 ступени: Х1 (35%), Х2 (70%), Х3 (100%);
//   нейтраль 0;
//   зона торможения «ТОРМОЗ» - 3 ступени: Т1 (35%), Т2 (70%), Т3 (100%).
// Положение рукоятки в кабине (FS_THROTTLE) масштабируется в -1..+1:
// Х1=+1/3, Х2=+2/3, Х3=+1, Т1=-1/3, Т2=-2/3, Т3=-1 - три фиксированных
// угла вперёд и три назад (CAB1/CAB2_KM_MAIN_HANDLE_POS.xml).
//------------------------------------------------------------------------------
static const int    KM_THRUST_STEPS     = 3;
static const int    KM_BRAKE_STEPS      = 3;
/// Доля тяги/торможения для ступени n: 35%, 70%, 100% (n = 1..3).
static const double KM_STEP_LEVEL[KM_THRUST_STEPS + 1] = { 0.0, 0.35, 0.70, 1.00 };
/// Обороты дизеля на ступенях тяги Х1..Х3, об/мин (600 - холостой ход).
static const double KM_STEP_RPM[KM_THRUST_STEPS + 1] = { 600.0, 950.0, 1400.0, 1900.0 };
/// Окно «двойного нажатия» A/D для быстрого сброса в нейтраль, с
static const double KM_DOUBLE_CLICK     = 0.35;
/// Пауза клавиши W/S после пуска дизеля (одна и та же клавиша), с
static const double KM_WARMUP_AFTER_START = 1.0;

#include "ALSN-coil.h"
#include "speedmap.h"
#include "brake-crane.h"
#include "loco-crane.h"

// Ручные объявления двух Windows API: windows.h целиком здесь вызывает
// конфликт std::byte в rpcndr.h, а нужны только GetModuleHandleExA и
// GetModuleFileNameA для поиска пути к самой DLL и CreateProcessW для запуска
// локального сервера Ollama без консольного окна.
#ifdef Q_OS_WIN
typedef void *HANDLE;
typedef unsigned long DWORD;
typedef int BOOL;
extern "C" __declspec(dllimport) int __stdcall GetModuleHandleExA(
    unsigned long flags, const char *module_name, void **module_handle);
extern "C" __declspec(dllimport) unsigned long __stdcall GetModuleFileNameA(
    void *module, char *file_name, unsigned long size);
#endif

// Панель №4 (Масса/ЭСУД/Приборная панель/Управление/Пуск/Стоп/Диагностика):
// геометрии в модели пока нет, но цепочка пуска по инструкции соблюдается —
// тумблеры включаются с клавиатуры Shift+7/1/2/3/4/5/6 (см. tu10-cabine1.xml).

// --- КЛУБ-У: уставки по «Инструкции по эксплуатации КЛУБ-У» (МПС РФ, 2002) ---
// Конструкционная скорость ТУ10: маршрутное ограничение выше не имеет смысла.
static const double KLUB_MAX_SPEED_KMH = 50.0;
// Превышение Vдоп, при котором включается свисток ЭПК (п. 5.5.1.2), км/ч.
static const double KLUB_WHISTLE_OVER = 1.0;
// Время на подтверждение бдительности и на снижение скорости после
// свистка: (6 ± 0,5) с (п. 5.4.2, 5.4.3, 5.5.1.2).
static const double KLUB_CHECK_TIMEOUT = 6.0;
// Время от установки контроллера в тяговую позицию до трогания (п. 5.3.1).
static const double KLUB_START_TIMEOUT = 70.0;
// Скорость по белому сигналу «Б» (п. 5.5.4.6) и в маневровом режиме (п. 5.7.1).
static const double KLUB_VBEL_KMH = 40.0;
static const double KLUB_MANEUVER_KMH = 60.0;
// Время самотеста (прогона ламп индикации) при включении КЛУБ-У, с.
static const double KLUB_SELFTEST_TIME = 3.0;

//------------------------------------------------------------------------------
Tu10Head::Tu10Head(QObject *parent) : Vehicle(parent)
{
    setModuleName("tu10-head");
}

//------------------------------------------------------------------------------
Tu10Head::~Tu10Head()
{
    // Выгрузка модуля (закрытие симулятора): сохраняем итоговую сессию рейса,
    // по которой лаунчер сразу после закрытия запускает deploy\ai\instructor.py.
    if (radio_init)
    {
        saveTripTelemetry(true);
    }
}

//------------------------------------------------------------------------------
void Tu10Head::initialization()
{
    Journal::instance()->info("Tu10Head: initialization");
    // Проверка и прогрев Ollama выполняются отдельно, чтобы не задерживать запуск симулятора.
    startOllamaWarmup();

    diesel = new Tu10Diesel(this);
    diesel->setName("Diesel");

    // Конфиг дизеля (disel.xml) читаем здесь: loadConfig() движок вызывает
    // раньше initialization(), когда объект дизеля ещё не создан.
    const QString cfg_dir = QFileInfo(config_path).absolutePath();
    if (!cfg_dir.isEmpty())
    {
        diesel->setCustomConfigDir(cfg_dir);
        diesel->read_config("disel", cfg_dir);
    }

    // Поездной кран машиниста усл. №395: штатный модуль RRS (krm395.dll,
    // класс BrakeCrane395). Он ведёт УР и потоки в ГР/ТМ по всем 7 положениям.
    // Путь к модулям берём из FileSystem (deploy/modules).
    {
        FileSystem &fs = FileSystem::getInstance();
        const QString modules_dir = QString::fromStdString(fs.getModulesDir());
        brake_crane = LOAD_MODULE(BrakeCrane, modules_dir + QDir::separator() + "krm395");
        if (brake_crane)
        {
            brake_crane->read_config("krm395");
            brake_crane->setChargePressure(0.50);   // зарядное давление УР, МПа
            brake_crane->init(brake_line_pressure, main_res_pressure);
            brake_crane->setHandlePosition(kran395_pos);   // I - зарядка (холодный запуск)
            brake_crane->setControl(&pressed_keys);
            Journal::instance()->info("Tu10Head: kran 395 (krm395) loaded");
        }
        else
        {
            Journal::instance()->error("Tu10Head: cannot load krm395 module");
        }
    }

    // Кран вспомогательного тормоза №254: штатный модуль RRS (kvt254.dll,
    // класс LocoCrane254). Рукоятка задаёт давление в тормозных цилиндрах
    // 0..4,0 кгс/см2 (0..0,40 МПа); питание - из напорной магистрали.
    {
        FileSystem &fs = FileSystem::getInstance();
        const QString modules_dir = QString::fromStdString(fs.getModulesDir());
        loco_crane = LOAD_MODULE(LocoCrane, modules_dir + QDir::separator() + "kvt254");
        if (loco_crane)
        {
            loco_crane->read_config("kvt254");
            loco_crane->init(brake_line_pressure, main_res_pressure);
            loco_crane->setHandlePosition(1.0);   // 4 ступень - полное торможение (стоянка)
            loco_crane->setControl(&pressed_keys);
            Journal::instance()->info("Tu10Head: kran 254 (kvt254) loaded");
        }
        else
        {
            Journal::instance()->error("Tu10Head: cannot load kvt254 module");
        }
    }

    // КЛУБ-У: приёмник АЛС и карта ограничений скорости.
    // Оба устройства - железнодорожные коннекторы, их опрашивает симулятор
    // через траектории trajectory-ALSN и trajectory-speedmap.
    alsn_coil = new CoilALSN(this);
    alsn_coil->setDirection(1);
    addRailwayConnector(alsn_coil, getLength() / 2.0);

    speedmap = new SpeedMap(this);
    speedmap->setDirection(1);
    addRailwayConnector(speedmap, getLength() / 2.0);

    // Дисплей БИЛ-УТ: восстановить координату места установки локомотива
    // (пикетаж из .traj) и литер ближайшего светофора для вывода вместо
    // заглушек. При ошибке остаются значения по умолчанию (ВОЛГОДОНСКАЯ).
    loadKlubRouteInfo();
    loadTripSession();

    // «Холодный» запуск: все органы - в исходное положение (АБ выключен,
    // дизель заглушен, состав заторможен краном 254, реверс 0, контроллер 0).
    setColdState();

    // Отладочный быстрый пуск: читаем из конфига активного поезда, который
    // ссылается на этот модуль (cfg\trains\*.xml: Module = tu10-head).
    quick_start_enabled = false;
    {
        const QString trains_dir = QString::fromStdString(
            FileSystem::getInstance().getTrainsDir());
        const QString module_cfg_name = QFileInfo(config_path).completeBaseName();
        const QDir trains(trains_dir);
        for (const QString &name : trains.entryList(QStringList() << "*.xml", QDir::Files))
        {
            CfgReader cfg;
            if (!cfg.load(trains.absoluteFilePath(name)))
                continue;
            QString mod, mcfg;
            cfg.getString("Vehicle", "Module", mod);
            cfg.getString("Vehicle", "ModuleConfig", mcfg);
            if (mod.compare(QStringLiteral("tu10-head"), Qt::CaseInsensitive) != 0)
                continue;
            if (!module_cfg_name.isEmpty() && !mcfg.isEmpty()
                && mcfg.compare(module_cfg_name, Qt::CaseInsensitive) != 0)
                continue;
            int quick = 0;
            cfg.getInt("ColdStart", "QuickStartEnabled", quick);
            quick_start_enabled = (quick != 0);
            Journal::instance()->info(QString("Tu10Head: train config %1, quick start %2")
                                      .arg(name, quick_start_enabled ? "разрешён (X)" : "выключен"));
            break;
        }
    }

    Journal::instance()->info("Tu10Head: devices created");
}

//------------------------------------------------------------------------------
// Исходное «холодное» состояние тепловоза.
// Модуль создаётся один раз, но вызывать функцию можно повторно (например,
// для отладки): все органы возвращаются в положение перед пуском.
//------------------------------------------------------------------------------
void Tu10Head::setColdState()
{
    // Основные АЗВ включены по умолчанию; штатные тумблеры холодного
    // запуска ниже остаются выключенными.
    for (int i = 0; i < 16; ++i) azv_on[i] = true;
    for (int i = 0; i < 16; ++i) prev_azv[i] = false;
    azv_click_edge = false;
    mass_on        = false;
    gauge_volt_bs    = 0.0;
    gauge_oil_ymz    = 0.0;
    gauge_water_temp = 20.0;
    gauge_voith_temp = 20.0;
    esud_on        = false;
    prib_panel_on  = false;
    control_on     = false;
    control_latch  = false;
    cab_diag       = false;
    diag_timer     = 0.0;
    diag_ready     = false;
    start_pulse    = 0.0;
    stop_pulse     = 0.0;

    // КЛУБ-У и ЭПК обесточены
    klub_powered      = false;
    prev_klub_powered = false;
    klub_power_manual = false;
    klub_power_forced_off = false;
    klub_selftest_rest = 0.0;
    epk_on            = false;
    epk_powered       = false;
    epk_armed         = false;
    epk_release_rest  = 0.0;

    // Тяга и торможение: реверсор в нейтрали, контроллер на нуле,
    // кран 254 - полное торможение, кран 395 - I (зарядка)
    thrust          = 0.0;
    km_thrust_pos   = 0;
    km_brake_pos    = 0;
    km_settle_rest  = 0.0;
    km_since_edge   = 99.0;
    traction_level  = 0.0;
    ed_brake_level  = 0.0;
    km_block_reason.clear();
    prev_km_A       = false;
    prev_km_D       = false;
    prev_km_X       = false;
    prev_km_W       = false;
    prev_km_S       = false;
    direction       = 0;
    kran_loco       = 4;
    prev_kran_loco  = 4;
    if (loco_crane)  loco_crane->setHandlePosition(1.0);
    kran395_pos     = 0;
    prev_kran395_pos = 0;
    if (brake_crane) brake_crane->setHandlePosition(0);

    // Пневматика холодного тепловоза: воздуха нет, компрессор не работает
    main_res_pressure   = 0.0;
    brake_line_pressure = 0.0;
    brake_cyl_pressure  = 0.0;
    brake_cyl_254       = 0.0;
    brake               = 0.0;

    // Прочее
    produvka_timer = 0.0;
    sand_on        = false;
    klub_auto_brake = false;
    klub_autostop   = false;
    klub_brake      = 0.0;
    klub_whistle    = false;
    klub_check_active = false;
    klub_check_horn   = false;

    startup_step = 0;
    startup_done = 0;

    if (diesel)
    {
        diesel->setStopCommand(true);
        diesel->setStartCommand(false);
    }
}

//------------------------------------------------------------------------------
void Tu10Head::loadConfig(QString cfg_path)
{
    Journal::instance()->info("Tu10Head: loadConfig " + cfg_path);
    config_path = cfg_path;
}

//------------------------------------------------------------------------------
void Tu10Head::process(const simulator_time_t &t, const double &dt)
{
    stepCabControls(dt);
    stepKeysControl(t.simulation_seconds, dt);

    // Контроллер машиниста: плавная перекладка рукоятки, набор тяги и
    // гидродинамического торможения (после обработки клавиш, до расчёта сил).
    stepController(dt);

    if (diesel) {
        diesel->step(t.simulation_seconds, dt);
    }

    applyTraction(dt);
    stepPneumatics(t.simulation_seconds, dt);

    // --- Рация ДСП: обмен состоянием с локальным голосовым сервисом ---
    stepRadio(dt);

    // --- Телеметрия рейса для ИИ-инструктора (last_trip.json) ---
    stepTripTelemetry(dt);

    // --- КЛУБ-У: опрос катушки АЛС и карты ограничений ---
    if (dt > 1e-6) {
        // Ускорение сглаживаем: скорость приходит квантованной, и «сырое»
        // значение скачет на ±0.6 м/с2, из-за чего табло КЛУБ-У мигает.
        const double raw_acceleration = (velocity - prev_velocity) / dt;
        cur_acceleration += (raw_acceleration - cur_acceleration) * qMin(1.0, 3.0 * dt);
        prev_velocity = velocity;
    }
    if (alsn_coil) alsn_coil->step(t.simulation_seconds, dt);
    if (speedmap)  speedmap->step(t.simulation_seconds, dt);

    // --- КЛУБ-У: питание и самотест при включении ---
    // Питание КЛУБ-У: тумблер «Управление» (control_on) либо прямой тумблер
    // питания пульта (control_inputs ID 109 - клик мышью по тумблеру в кабине),
    // либо одиночная клавиша O (без Shift) - переключатель klub_power_manual.
    // При фронте включения запускается самотест (прогон ламп индикации) -
    // на это время все ячейки БИЛ подсвечиваются (fillKlubSignals), затем
    // индикация возвращается в рабочий режим.
    applyKlubPower();
    if (klub_selftest_rest > 0.0)
    {
        klub_selftest_rest = qMax(0.0, klub_selftest_rest - dt);
        if (klub_selftest_rest <= 0.0) klub_selftest_rest = 0.0;
    }

    // --- КЛУБ-У: контроль скорости и проверка бдительности ---
    stepKlubSafety(dt);

    // --- Проверка тормозов: продувка магистрали и кран 395 ---
    stepBrakeTest(t, dt);

    // --- Отдаём сигналы во viewer напрямую в analogSignal ---
    std::vector<float>* as = getAnalogSignals();
    if (as)
    {
        // Массив должен быть не короче SS_SIGNALS_NUM: туда пишутся и
        // показания приборов (0..223), и управляющие сигналы звуков
        // (600..617, см. SoundSignalId и tu10/sounds.xml).
        if (as->size() < FS_RUN_CONTROLS_END) as->resize(FS_RUN_CONTROLS_END, 0.0f);
        if (as->size() < SS_SIGNALS_NUM) as->resize(SS_SIGNALS_NUM, 0.0f);
        // Индексы рации начинаются со 236 (после звуковых сигналов 600..617)
        if (as->size() < (size_t)FS_RADIO_END) as->resize(FS_RADIO_END, 0.0f);
        pushRadioSignals();

        static double _as_log_t = 0.0;
        _as_log_t += dt;
        if (_as_log_t >= 2.0) {
            _as_log_t = 0.0;
            Journal::instance()->info(QString("Tu10Head AS: speed=%1 dir=%2 thr=%3 brk=%4 | main=%5 line=%6 cyl=%7 rpm=%8 | k395=%9 k254=%10 | m=%11 e=%12 pp=%13 u=%14 st=%15")
                .arg((*as)[FS_SPEED], 0, 'f', 2)
                .arg((*as)[FS_REVERSOR], 0, 'f', 2)
                .arg((*as)[FS_THROTTLE], 0, 'f', 2)
                .arg((*as)[FS_BRAKE], 0, 'f', 2)
                .arg((*as)[FS_MAIN_RES], 0, 'f', 2)
                .arg((*as)[FS_BRAKE_LINE], 0, 'f', 2)
                .arg((*as)[FS_BRAKE_CYL], 0, 'f', 2)
                .arg((*as)[FS_CURRENT], 0, 'f', 2)
                .arg(kran395_pos)
                .arg(kran_loco)
                .arg(mass_on ? 1 : 0)
                .arg(esud_on ? 1 : 0)
                .arg(prib_panel_on ? 1 : 0)
                .arg(control_on ? 1 : 0)
                .arg(cab_start ? 1 : 0));
        }
        // Скорость: км/ч -> 0..1 (диапазон 0..60 км/ч)
        double speed_kmh = qAbs(velocity) * 3.6;
        float  speed_norm = static_cast<float>(qBound(0.0, speed_kmh / 60.0, 1.0));

        if (as->size() > (size_t)FS_SPEED)      (*as)[FS_SPEED]      = speed_norm;
        if (as->size() > (size_t)FS_REVERSOR)   (*as)[FS_REVERSOR]   = static_cast<float>(direction);
        // Контроллер машиниста: -1 (торможение) ... 0 (нейтраль) ... +1 (тяга).
        // По этому сигналу рукоятка встаёт на 3 фиксированных угла вперёд
        // (Ход 1..3) и 3 назад (Тормоз 1..3) - CAB1_KM_MAIN_HANDLE_POS.xml.
        if (as->size() > (size_t)FS_THROTTLE)   (*as)[FS_THROTTLE]   = static_cast<float>(controllerHandlePos());
        if (as->size() > (size_t)FS_BRAKE)      (*as)[FS_BRAKE]      = static_cast<float>(brake);

        // Обороты дизеля: 0..2150 -> 0..1
        if (diesel) {
            double rpm = diesel->getRPM();
            float rpm_norm = static_cast<float>(qBound(0.0, rpm / 2150.0, 1.0));
            if (as->size() > (size_t)FS_DIESEL_RPM) (*as)[FS_DIESEL_RPM] = rpm_norm;
        }

        // --- Показания приборов кабины ---
        // Напорная магистраль: 0..1.0 МПа
        if (as->size() > (size_t)FS_MAIN_RES)
            (*as)[FS_MAIN_RES] = static_cast<float>(qBound(0.0, main_res_pressure / 1.0, 1.0));

        // Тормозная магистраль: 0..1.0 МПа
        if (as->size() > (size_t)FS_BRAKE_LINE)
            (*as)[FS_BRAKE_LINE] = static_cast<float>(qBound(0.0, brake_line_pressure / 1.0, 1.0));

        // Тормозные цилиндры: 0..0.4 МПа
        if (as->size() > (size_t)FS_BRAKE_CYL)
            (*as)[FS_BRAKE_CYL] = static_cast<float>(qBound(0.0, brake_cyl_pressure / 0.4, 1.0));

        // Тахометр на месте «ТОК»: 0..2150 об/мин
        if (as->size() > (size_t)FS_CURRENT)
            (*as)[FS_CURRENT] = static_cast<float>(qBound(0.0, (diesel ? diesel->getRPM() : 0.0) / 2150.0, 1.0));

        // Приборы левого щитка: напряжение БС, давление масла, температуры воды и VOITH.
        // Сигналы 209 (БС, 0..36 В), 210 (масло, 0..1 МПа),
        // 211 (вода, 40..120 °C), 212 (VOITH, 40..140 °C) нормируются в 0..1.
        {
            const bool g_run = diesel && diesel->isRunning();
            const double g_rpm = diesel ? diesel->getRPM() : 0.0;
            const double g_rpm_n = qBound(0.0, g_rpm / 2150.0, 1.0);
            const double g_load = qMax(traction_level, qBound(0.0, qAbs(velocity) * 3.6 / 60.0, 1.0));

            // Напряжение: 0 при выключенной массе, 24.2 В от АКБ, 28.0 В при работе дизеля
            const double volt_target = !mass_on ? 0.0 : (g_run ? 28.0 : 24.2);
            gauge_volt_bs += (volt_target - gauge_volt_bs) * qMin(1.0, dt * 1.5);

            // Давление масла: 0 при заглушенном дизеле, 0.35..0.65 МПа по оборотам
            const double oil_target = g_run ? 0.35 + 0.30 * g_rpm_n : 0.0;
            gauge_oil_ymz += (oil_target - gauge_oil_ymz) * qMin(1.0, dt * 0.8);

            // Температуры: прогрев до 82 °C (вода) и 88 °C (VOITH) под нагрузкой, остывание до 20 °C
            const double water_target = g_run ? 70.0 + 12.0 * g_load : 20.0;
            const double voith_target = g_run ? 60.0 + 28.0 * g_load : 20.0;
            gauge_water_temp += (water_target - gauge_water_temp) * qMin(1.0, dt * (g_run ? 0.02 : 0.004));
            gauge_voith_temp += (voith_target - gauge_voith_temp) * qMin(1.0, dt * (g_run ? 0.015 : 0.004));

            if (as->size() > 209) (*as)[209] = static_cast<float>(qBound(0.0, gauge_volt_bs / 36.0, 1.0));
            if (as->size() > 210) (*as)[210] = static_cast<float>(qBound(0.0, gauge_oil_ymz / 1.0, 1.0));
            if (as->size() > 211) (*as)[211] = static_cast<float>(qBound(0.0, (gauge_water_temp - 40.0) / 80.0, 1.0));
            if (as->size() > 212) (*as)[212] = static_cast<float>(qBound(0.0, (gauge_voith_temp - 40.0) / 100.0, 1.0));
        }

        // Уравнительный резервуар (УР) крана 395: 0..1.0 МПа
        if (as->size() > (size_t)FS_ER_PRESSURE)
        {
            const double er = brake_crane ? brake_crane->getERpressure() : brake_line_pressure;
            (*as)[FS_ER_PRESSURE] = static_cast<float>(qBound(0.0, er / 1.0, 1.0));
        }

        // Положения кранов - для анимации рукояток.
        // У крана 395 семь положений, поэтому нормируем pos/6.
        if (as->size() > (size_t)FS_KRAN_MAIN)
            (*as)[FS_KRAN_MAIN] = static_cast<float>(qBound(0, kran395_pos, 6) / 6.0);
        // Кран 254: положение рукоятки 0..1 (0 - отпуск, 1.0 - полное
        // торможение). XML-анимации размечены по позициям крана.
        if (as->size() > (size_t)FS_KRAN_LOCO)
        {
            const double hp = loco_crane ? loco_crane->getHandlePosition() : 0.0;
            (*as)[FS_KRAN_LOCO] = static_cast<float>(qBound(0.0, hp, 1.0));
        }

        // Панель №4 - для анимации ключей, тумблеров и кнопок
        if (as->size() > (size_t)FS_MASS)       (*as)[FS_MASS]       = mass_on       ? 1.0f : 0.0f;
        if (as->size() > (size_t)FS_ESUD)       (*as)[FS_ESUD]       = esud_on       ? 1.0f : 0.0f;
        if (as->size() > (size_t)FS_PRIB_PANEL) (*as)[FS_PRIB_PANEL] = prib_panel_on ? 1.0f : 0.0f;
        if (as->size() > (size_t)FS_CONTROL)    (*as)[FS_CONTROL]    = control_on    ? 1.0f : 0.0f;
        if (as->size() > (size_t)FS_START_BTN)  (*as)[FS_START_BTN]  = (cab_start_button || getKeyState(KEY_4, 0)) ? 1.0f : 0.0f;
        if (as->size() > (size_t)FS_STOP_BTN)   (*as)[FS_STOP_BTN]   = (cab_stop_button || getKeyState(KEY_5, 0)) ? 1.0f : 0.0f;
        if (as->size() > (size_t)FS_DIAG_BTN)   (*as)[FS_DIAG_BTN]   = (cab_diag_button || (getKeyState(KEY_6) && getKeyState(KEY_Shift_L))) ? 1.0f : 0.0f;
        if (as->size() > (size_t)FS_EPK_TOGGLE) (*as)[FS_EPK_TOGGLE]  = epk_on        ? 1.0f : 0.0f;
        if (as->size() > (size_t)FS_KLUB_TOGGLE)(*as)[FS_KLUB_TOGGLE] = klub_powered  ? 1.0f : 0.0f;
        if (as->size() > (size_t)FS_RB_BTN)     (*as)[FS_RB_BTN]      = (cab_rb_button || getKeyState(KEY_C) || getKeyState(KEY_Shift_R)) ? 1.0f : 0.0f;
        for (int i = 0; i < 16; ++i)
            if (as->size() > static_cast<size_t>(FS_AZV_1 + i))
                (*as)[FS_AZV_1 + i] = azv_on[i] ? 1.0f : 0.0f;

        // --- данные для дисплея КЛУБ-У ---
        fillKlubSignals(as, t);

        // --- Звуки «холодного» запуска: цепочка АКБ -> тумблеры -> дизель ---
        // Управляющий сигнал для tu10/sounds.xml: float-сигнал состояния звука
        // (см. common-headers/sound-signal.h). Значение 0.0 трактуется как
        // «звук выключен», поэтому для молчащих звуков пишем -100.999.
        //
        // sound_state_t::state - счётчик включений: play() дергает OpenAL только
        // при смене значения. Поэтому для зацикленных звуков (дизель, компрессор,
        // песочница) пишем постоянное state=1 и play() вызывается один раз,
        // а для однократных (щелчки, воздух) переключаем state 1<->2 на каждый
        // фронт, чтобы звук проигрывался заново.
        auto soundLoop = [](bool play, float volume = 1.0f, float pitch = 1.0f) -> float
        {
            if (!play) return sound_state_t::createSoundSignal(false);
            sound_state_t ss(true, volume, pitch);
            return ss.createSoundSignal();
        };
        auto soundOnce = [](bool play, bool &prev_play) -> float
        {
            // Однократный звук: play() вызывается setSoundState() только при
            // смене счётчика включений. Поэтому дёргаем play() по фронту
            // play: false->true. Пока play держится true (таймер не истёк),
            // звук доигрывает сам, повторных play() не даём.
            if (!play)
            {
                prev_play = false;
                return sound_state_t::createSoundSignal(false);
            }
            if (prev_play) return sound_state_t::createSoundSignal(true, 1.0f, 1.0f);
            prev_play = true;
            static char once_state = 1;
            once_state = (once_state == 1) ? 2 : 1;
            return sound_state_t::createSoundSignal(once_state, 1.0f, 1.0f);
        };

        // 600: щелчок АКБ «Масса» и тумблеров - по фронту включения
        const bool power_edge = (mass_on != prev_mass_on) ||
                                (esud_on != prev_esud_on) ||
                                (prib_panel_on != prev_prib_on) ||
                                (control_on != prev_control_on);
        (*as)[SS_POWER_ON] = soundOnce(power_edge, snd_power_prev);

        // Отладка: журнал при каждом включении/выключении тумблеров панели -
        // так проще проверить цепочку «холодного» запуска по журналу сервера.
        if (power_edge)
        {
            Journal::instance()->info(QString::fromUtf8(
                "Tu10Head: тумблеры АБ=%1 ЭСУД=%2 Приборы=%3 Управление=%4")
                .arg(mass_on ? QString::fromUtf8("вкл") : QString::fromUtf8("выкл"))
                .arg(esud_on ? QString::fromUtf8("вкл") : QString::fromUtf8("выкл"))
                .arg(prib_panel_on ? QString::fromUtf8("вкл") : QString::fromUtf8("выкл"))
                .arg(control_on ? QString::fromUtf8("вкл") : QString::fromUtf8("выкл")));
        }

        // 601: реле ЭСУД - по готовности диагностики
        (*as)[SS_ESUD_RELAY] = soundOnce(diag_ready && !prev_diag_ready, snd_esud_prev);

        // 602: стартер - пока идёт прокрутка (cranking), один раз за пуск
        const bool cranking = diesel && !diesel->isRunning() && start_pulse > 0.0;
        (*as)[SS_DIZEL_START] = soundOnce(cranking, snd_start_prev);

        // 603: работающий дизель - зацикленный, громкость и питч по оборотам
        {
            const bool running = diesel && diesel->isRunning();
            float volume = 0.0f;
            float pitch = 1.0f;
            if (running && diesel)
            {
                const double rpm = diesel->getRPM();
                volume = static_cast<float>(qBound(0.25, 0.35 + 0.55 * rpm / 2150.0, 0.95));
                pitch = static_cast<float>(qBound(0.75, 0.70 + 0.55 * rpm / 2150.0, 1.45));
            }
            (*as)[SS_DIZEL_RUN] = soundLoop(running, volume, pitch);
        }

        // 604: компрессор - работает вместе с дизелем
        (*as)[SS_COMPRESSOR] = soundLoop(diesel && diesel->isRunning());

        // 605: продувка ТМ (клавиша G)
        (*as)[SS_PRODUVKA] = soundOnce(produvka_timer > 0.0, snd_prod_prev);

        // 606..609: штатные звуки крана 395 из BrakeCrane395.
        // Устройство само ведёт громкость по потокам УР/ТМ и счётчик
        // включений щелчка при смене положения.
        // Щелчок - по фронту смены положения рукоятки (звук 606).
        const int prev_kran_pos = prev_kran395_pos;
        const bool kran_moved = (kran395_pos != prev_kran_pos);
        const bool kran_emerg_edge = (kran395_pos == 6) && (prev_kran_pos != 6);
        (*as)[SS_KRAN395_CLICK] = soundOnce(kran_moved, snd_395c_prev);
        (*as)[SS_KRAN395_EMERG] = soundOnce(kran_emerg_edge, snd_395emg_prev);
        prev_kran395_pos = kran395_pos;

        // Шум воздуха: громкость ведём по расходу крана в тормозную
        // магистраль (QBP > 0 - наполнение, QBP < 0 - разрядка).
        // Штатный BrakeCrane395 отдаёт свои звуки в виде "состояние +
        // громкость", причём состояние постоянно равно 1; такой сигнал
        // SoundManager принимает за уже играющий звук и не запускает его.
        // Поэтому сигналы 607/608 формируем сами.
        float kran_vpu = 0.0f;
        float kran_vyp = 0.0f;
        if (brake_crane)
        {
            const double q_bp = brake_crane->getBPflow();
            if (q_bp > 1.0e-6)
                kran_vpu = static_cast<float>(qBound(0.10, q_bp * 150.0, 1.0));
            if (q_bp < -1.0e-6)
                kran_vyp = static_cast<float>(qBound(0.10, -q_bp * 150.0, 1.0));
        }
        (*as)[SS_KRAN395_VPU] = soundLoop(kran_vpu > 0.0f, kran_vpu);
        (*as)[SS_KRAN395_VYP] = soundLoop(kran_vyp > 0.0f, kran_vyp);


        // 610..612: кран 254
        // 610..612: кран 254 - щелчок и шум воздуха в тормозных цилиндрах.
        // LocoCrane254 отдаёт громкость потоков без смены состояния, поэтому
        // сигналы формируем сами по потоку QBC (как у крана 395).
        const bool kran254_moved = (kran_loco != prev_kran_loco);
        (*as)[SS_KRAN254_CLICK] = soundOnce(kran254_moved, snd_254c_prev);
        prev_kran_loco = kran_loco;

        float k254_vpu = 0.0f;      // наполнение ТЦ (612)
        float k254_vyp = 0.0f;      // разрядка ТЦ (611)
        if (loco_crane)
        {
            const double q_bc = loco_crane->getBCflow();
            if (q_bc > 1.0e-6)
                k254_vpu = static_cast<float>(qBound(0.10, q_bc * 150.0, 1.0));
            if (q_bc < -1.0e-6)
                k254_vyp = static_cast<float>(qBound(0.10, -q_bc * 150.0, 1.0));
        }
        (*as)[SS_KRAN254_VPU] = soundLoop(k254_vpu > 0.0f, k254_vpu);
        (*as)[SS_KRAN254_VYP] = soundLoop(k254_vyp > 0.0f, k254_vyp);

        // 613: свисток ЭПК - при требовании подтверждения бдительности
        (*as)[SS_EPK_WHISTLE] = soundLoop(klub_whistle || klub_check_horn);

        // 614: кнопка клавиатуры КЛУБ-У
        (*as)[SS_KLUB_KEY] = soundOnce(klub_flash_timer > 0.0, snd_klubkey_prev);

        // 615: включение КЛУБ-У - однократно при подаче питания
        (*as)[SS_KLUB_ON] = soundOnce(control_on && !prev_control_on, snd_klubon_prev);

        // 616: песочница - пока удерживается клавиша V
        (*as)[SS_SAND] = soundLoop(sand_on);

        // 617: реле/контактор - при смене состояния тумблеров
        (*as)[SS_RELAY] = soundOnce(power_edge, snd_power_prev);
        (*as)[SS_AZV_CLICK] = soundOnce(azv_click_edge, snd_azv_prev);
        azv_click_edge = false;

        // --- ЭПК: питание от АБ и отпуск тормоза по подтверждению (РБ) ---
        stepEpk(dt);

        // Запоминаем состояние для фронтовой детекции на следующем шаге
        prev_mass_on    = mass_on;
        prev_esud_on    = esud_on;
        prev_prib_on    = prib_panel_on;
        prev_control_on = control_on;
        prev_diag_ready = diag_ready;

        // --- Пошаговый статус «холодного» запуска и питание приборов ---
        // Сигналы 226..233 - для HUD кабины и подсказки курсанту (см. MyGui).
        // 226 - питание приборов (АБ -> Приборная панель), 227 - готовность к
        // пуску дизеля, 228 - число выполненных этапов, 229 - номер текущего
        // этапа, 230 - количество этапов, 231 - тумблер «Управление»,
        // 232 - питание КЛУБ-У, 233 - ЭПК включён и взведён,
        // 234 - дизель работает, 235 - настройка КЛУБ-У (резервом) выполнена.
        {
            const bool diesel_running = diesel && diesel->isRunning();
            const double diesel_rpm = diesel ? diesel->getRPM() : 0.0;
            buildStartupHint(diesel_running, diesel_rpm);

            const bool instr_powered = mass_on && prib_panel_on && azv_on[4];
            if (as->size() > 226) (*as)[226] = instr_powered ? 1.0f : 0.0f;
            // 227: готовность к пуску (дизель ещё не запущен и цепочка пройдена)
            if (as->size() > 227) (*as)[227] = (dieselStartBlockReason().isEmpty() && !diesel_running) ? 1.0f : 0.0f;
            if (as->size() > 228) (*as)[228] = static_cast<float>(startup_done);
            if (as->size() > 229) (*as)[229] = static_cast<float>(startup_step);
            if (as->size() > 230) (*as)[230] = static_cast<float>(STARTUP_STEPS_NUM);
            if (as->size() > 231) (*as)[231] = control_on ? 1.0f : 0.0f;
            if (as->size() > 232) (*as)[232] = klub_powered ? 1.0f : 0.0f;
            if (as->size() > 233) (*as)[233] = (epk_on && epk_armed) ? 1.0f : 0.0f;
            // 234: дизель работает (для HUD: «пуск заблокирован» показываем
            // только до запуска, когда он реально ещё нужен)
            if (as->size() > 234) (*as)[234] = diesel_running ? 1.0f : 0.0f;
            // 235: настройка КЛУБ-У подтверждена «ВК» (0 ос., 0 ваг., 0 т)
            if (as->size() > 235) (*as)[235] = klubSetupDone() ? 1.0f : 0.0f;
        }

        // отладочный вывод КЛУБ-У (раз в 2 с)
        static double _klub_log_t = 0.0;
        _klub_log_t += dt;
        if (_klub_log_t >= 2.0) {
            _klub_log_t = 0.0;
            Journal::instance()->info(QString("Tu10Head KLUB: size=%1 code=%2 spd=%3 lim=%4 coord=%5 dist=%6 time=%7 acc=%8")
                .arg(static_cast<int>(as->size()))
                .arg((*as)[182], 0, 'f', 0)
                .arg((*as)[190], 0, 'f', 1)
                .arg((*as)[191], 0, 'f', 0)
                .arg((*as)[179], 0, 'f', 1)
                .arg((*as)[194], 0, 'f', 1)
                .arg((*as)[206], 0, 'f', 0)
                .arg((*as)[199], 0, 'f', 2));
        }
    }
}

//------------------------------------------------------------------------------
// Пневматика и ток тяговых электродвигателей.
// Величины нужны только для показаний приборов в кабине, на динамику вагона
// влияет по-прежнему brake (положение крана).
//------------------------------------------------------------------------------
void Tu10Head::stepPneumatics(const double &t, const double &dt)
{
    const bool running = (diesel && diesel->isRunning());

    // Компрессор наполняет напорную магистраль, пока работает дизель.
    // Предел 0,9 МПа; протечки компрессор восполняет до этого давления.
        if (running && azv_on[7])
    {
        // Компрессор качает ГР плавно до 8,0 атм (0,80 МПа) и держит его;
        // выше - предохранительный клапан не даёт (небольшой запас до 0,85).
        if (main_res_pressure < 0.84)
            main_res_pressure = qMin(0.84, main_res_pressure + 0.035 * dt);
        else
            main_res_pressure = qMin(0.84, main_res_pressure);
    }

    // --- Поездной кран машиниста усл. №395 ---
    // Работает штатная модель RRS (BrakeCrane395, модуль krm395):
    //   I   - зарядка УР и ТМ из ГР со сверхзарядкой;
    //   II  - поездное, стабилизация УР на зарядном давлении;
    //   III - перекрыша без питания (УР и ТМ отсечены);
    //   IV  - перекрыша с питанием (ТМ подпитывается от УР);
    //   Va  - медленная разрядка УР и ТМ;
    //   V   - служебное торможение;
    //   VI  - экстренное.
    if (brake_crane)
    {
        brake_crane->setFLpressure(main_res_pressure);
        brake_crane->setBPpressure(brake_line_pressure);
        brake_crane->setChargePressure(0.50);
        brake_crane->step(t, dt);

        // Положение рукоятки меняют ; / ' (внутри модели) и клик/клавиши.
        const int pos = qBound(0, static_cast<int>(qRound(brake_crane->getHandlePosition() * 6.0)), 6);
        if (pos != kran395_pos)
        {
            kran395_pos = pos;
            Journal::instance()->info(QString("Tu10Head: kran 395 -> %1 (%2)")
                .arg(kran395_pos)
                .arg(brake_crane->getPositionName()));
        }

        // Тормозная магистраль: объём трубы, как в vl60pk
        const double V_bp = qMax(0.005, length * 0.0343 * 0.0343 * Physics::PI / 4.0);
        brake_line_pressure += brake_crane->getBPflow() * dt / V_bp;
        brake_line_pressure = qBound(0.0, brake_line_pressure, 0.60);

        // Питательная (напорная) магистраль: запас воздуха локомотива
        const double V_fl = 0.60;
        main_res_pressure += brake_crane->getFLflow() * dt / V_fl;
        main_res_pressure = qBound(0.0, main_res_pressure, 0.90);

        // Компрессор на работающем дизеле держит ГР на рабочем давлении
        // (~8 атм): восполняет расход кранов 395 и 254 и утечки.
        if (running && azv_on[7] && main_res_pressure < 0.84)
            main_res_pressure = qMin(0.84, main_res_pressure + 0.035 * dt);
    }

    // --- Кран вспомогательного тормоза №254 (kvt254) ---
    // Штатная модель: давление в ТЦ задаётся рукояткой напрямую
    // (0..4,0 кгс/см2), питание берётся из напорной магистрали.
    if (loco_crane)
    {
        loco_crane->setFLpressure(main_res_pressure);
        loco_crane->setBCpressure(brake_cyl_254);
        loco_crane->setILpressure(0.0);
        loco_crane->step(t, dt);

        // Тормозные цилиндры - объём 5 л, в который работает кран 254.
        // (Было 20 л: отпуск с 0,4 МПа до 0,02 МПа занимал ~11 с, и тяга
        // долго ждала brake<=0.05. Теперь отпуск ~2,5 с.)
        const double V_bc = 0.005;
        brake_cyl_254 += loco_crane->getBCflow() * dt / V_bc;
        brake_cyl_254 = qBound(0.0, brake_cyl_254, 0.45);

        // Расход воздуха из напорной магистрали
        const double V_fl = 0.60;
        main_res_pressure += loco_crane->getFLflow() * dt / V_fl;
        main_res_pressure = qBound(0.0, main_res_pressure, 0.90);

        // Ступень рукоятки (клавиши [ и ] ведёт сама модель)
        const double step = qBound(0.0, loco_crane->getHandlePosition(), 1.0);
        const int pos = qBound(0, static_cast<int>(qRound(step * 4.0)), 4);
        if (pos != kran_loco)
        {
            kran_loco = pos;
            Journal::instance()->info(QString("Tu10Head: kran 254 -> %1").arg(kran_loco));
        }
    }

    // Утечки ТМ
    brake_line_pressure -= 1.0e-4 * brake_line_pressure * dt;
    if (brake_line_pressure < 0.0) brake_line_pressure = 0.0;

    // --- Тормозные цилиндры ---
    // От разрядки магистрали (воздухораспределитель 292М) плюс прямое
    // торможение краном 254 (0..5 -> 0..0,38 МПа).
    double cyl_from_line = (0.50 - brake_line_pressure) * 1.15;
    if (cyl_from_line < 0.0) cyl_from_line = 0.0;

    // Кран 254 задаёт давление в ТЦ напрямую (штатная модель kvt254)
    double target_cyl = qMax(cyl_from_line, brake_cyl_254);
    if (target_cyl > 0.40) target_cyl = 0.40;

    // Аварийное торможение (автостоп КЛУБ-У или срыв ЭПК): воздух в ТЦ
    // подаётся от ГР, но только если дизель работает и ГР наполнена.
    // На холодном тепловозе без воздуха аварийное торможение невозможно.
    if (klub_brake > 0.0 && running)
    {
        const double cyl_from_klub = klub_brake * 0.38;
        if (cyl_from_klub > target_cyl) target_cyl = cyl_from_klub;
    }

    const double k_cyl = (target_cyl > brake_cyl_pressure) ? 1.2 : 0.8;
    brake_cyl_pressure += (target_cyl - brake_cyl_pressure) * qMin(1.0, k_cyl * dt);
    if (brake_cyl_pressure < 0.0) brake_cyl_pressure = 0.0;

    // Эффективность тормоза для динамики: 0..1 по давлению в цилиндрах
    brake = qBound(0.0, brake_cyl_pressure / 0.40, 1.0);

    // Расход воздуха из напорной магистрали на торможение
    main_res_pressure -= brake_cyl_pressure * 0.004 * dt;
    if (main_res_pressure < 0.0) main_res_pressure = 0.0;

    // Ток ТЭД: растёт с положением контроллера и оборотами дизеля
    // При заблокированной тяге (реверсор в нейтрали, выключен тумблер
    // «Управление», срыв ЭПК) тока нет, даже если рукоятка стоит в позиции.
    double target_current = 0.0;
    if (running && traction_level > 0.0 && tractionPermitted())
    {
        const double rpm_norm = qBound(0.0, diesel->getRPM() / 2150.0, 1.0);
        target_current = traction_level * 1000.0 * (0.35 + 0.65 * rpm_norm);
    }
    traction_current += (target_current - traction_current) * qMin(1.0, 2.5 * dt);
    if (traction_current < 0.0) traction_current = 0.0;
}

//------------------------------------------------------------------------------
// Проверка тормозов: продувка тормозной магистрали (клавиша G) и отсчёт
// таймеров звуков кранов 395/254. Проверка работы крана машиниста - это
// смена его положений (Space/H/B или клик по рукоятке), звуки воздуха
// формируются в stepCabControls/stepKeysControl.
//------------------------------------------------------------------------------
void Tu10Head::stepBrakeTest(const simulator_time_t &t, double dt)
{
    Q_UNUSED(t)

    // Отсчёт таймеров однократных звуков
    auto tick = [dt](double &timer)
    {
        if (timer > 0.0) timer = qMax(0.0, timer - dt);
    };

    tick(produvka_timer);

    // Продувка ТМ: кратковременное падение давления в тормозной магистрали.
    // Показания манометра ТМ (FS_BRAKE_LINE) реагируют, воздухораспределитель
    // на это не откликается - это проверка, а не торможение.
    if (produvka_timer > 0.0)
    {
        brake_line_pressure -= 0.12 * dt;
        if (brake_line_pressure < 0.32) brake_line_pressure = 0.32;
    }
}

//------------------------------------------------------------------------------
// Задать положение крана машиниста 395 (0-I ... 6-VI).
// Модель крана переключает позицию мгновенно; звук щелчка и воздуха
// формирует сам BrakeCrane395.
//------------------------------------------------------------------------------
void Tu10Head::setKran395(int pos)
{
    pos = qBound(0, pos, 6);
    kran395_pos = pos;
    if (brake_crane)
        brake_crane->setHandlePosition(pos);
    Journal::instance()->info(QString("Tu10Head: kran 395 -> %1 (%2)")
        .arg(pos)
        .arg(kran395PosName(pos)));
}

//------------------------------------------------------------------------------
// Полное название позиции крана машиниста усл. №395.
// Используется для подсказки/статуса и журнала.
//------------------------------------------------------------------------------
QString Tu10Head::kran395PosName(int pos)
{
    switch (qBound(0, pos, 6))
    {
    case 0: return QString::fromUtf8("I (Зарядка/отпуск)");
    case 1: return QString::fromUtf8("II (Поездное)");
    case 2: return QString::fromUtf8("III (Перекрыша без питания)");
    case 3: return QString::fromUtf8("IV (Перекрыша с питанием)");
    case 4: return QString::fromUtf8("VА (Служебное малым темпом)");
    case 5: return QString::fromUtf8("V (Служебное торможение)");
    case 6: return QString::fromUtf8("VI (Экстренное)");
    }
    return QString::fromUtf8("?");
}

//------------------------------------------------------------------------------
// Задать ступень крана вспомогательного тормоза 254.
// Ступени соответствуют штатным ступеням давления kvt254:
//   0 - отпуск (0), 1 - 1,3, 2 - 2,0, 3 - 3,0, 4 - 4,0 кгс/см2.
//------------------------------------------------------------------------------
void Tu10Head::setKran254(int pos)
{
    static const double steps[5] = {0.0, 0.325, 0.5, 0.752, 1.0};

    pos = qBound(0, pos, 4);
    kran_loco = pos;
    if (loco_crane)
        loco_crane->setHandlePosition(steps[pos]);
    Journal::instance()->info(QString("Tu10Head: kran 254 -> %1 (%2)")
        .arg(pos)
        .arg(kran254PosName(pos)));
}

//------------------------------------------------------------------------------
// Полное название позиции крана вспомогательного тормоза усл. №254.
// Пять фиксированных ступеней давления (0/1,3/2,0/3,0/4,0 кгс/см2).
//------------------------------------------------------------------------------
QString Tu10Head::kran254PosName(int pos)
{
    switch (qBound(0, pos, 4))
    {
    case 0: return QString::fromUtf8("I (Отпускная)");
    case 1: return QString::fromUtf8("II (Поездная 1,3)");
    case 2: return QString::fromUtf8("III (Торможение 2,0)");
    case 3: return QString::fromUtf8("IV (Торможение 3,0)");
    case 4: return QString::fromUtf8("V (Торможение 4,0)");
    }
    return QString::fromUtf8("?");
}

//------------------------------------------------------------------------------
// Управление органами кабины (мышь через IOController).
// Движок пишет нажатия в control_inputs[кабина][ID], модуль их читает.
//
// ВАЖНО: IOController ищет управляемый объект по имени МЕША, которое
// возвращает picker (у мешей в glTF есть суффикс .001/.002/.004), а не по
// имени узла. Поэтому ObjectName в tu10-cabine1.xml заданы как
// CAB1_KM_MAIN_HANDLE_POS.002 и т.д.
//
// ID (см. cfg/vehicles/tu10-head/tu10-cabine1.xml):
//   100 - контроллер машиниста: удерживать ЛКМ - набор тяги
//   101 - реверсор:             клик - переключить ход (0 -> +1 -> -1 -> 0)
//   102 - кран тормоза (254):   удерживать ЛКМ - набор торможения
//   103 - кран локомотива (394):удерживать ЛКМ - отпуск тормоза
//   110 - пуск дизеля (кнопка панели №4, пока в модели нет геометрии)
//   111 - стоп дизеля (кнопка панели №4, пока в модели нет геометрии)
//------------------------------------------------------------------------------
void Tu10Head::stepCabControls(double dt)
{
    cab_start = false;
    cab_stop  = false;

    if (control_inputs.empty()) return;

    // Орган включён, если он включён хотя бы в одной кабине
    auto cabValue = [this](const int id) -> bool
    {
        for (const auto &cab : control_inputs)
        {
            if (cab.value(id, 0.0f) > 0.5f) return true;
        }
        return false;
    };

    // Фронт: +1 - нажатие, -1 - отпускание
    auto edge = [&cabValue](const int id, bool &prev) -> int
    {
        const bool cur = cabValue(id);
        int e = 0;
        if      (cur && !prev) e =  1;
        else if (!cur && prev) e = -1;
        prev = cur;
        return e;
    };

    // Контроллер машиниста (КМ): пока держим ЛКМ на рукоятке - плавно
    // набираем тягу. Отпустили - тяга остаётся набранной.
    // Клик по рукоятке КМ в кабине - одна ступень вперёд: из нейтрали в
    // Х1, далее до Х3; после Х3 повторный клик возвращает в нейтраль.
    // Торможение контроллером - клавишей D (зона Т1..Т3).
    if (edge(100, prev_ctrl_km) > 0)
    {
        if (km_thrust_pos >= KM_THRUST_STEPS) km_thrust_pos = 0;
        else                                  ++km_thrust_pos;
        km_brake_pos = 0;
        km_since_edge = 0.0;
        Journal::instance()->info(QString::fromUtf8("Tu10Head КМ: клик по рукоятке -> %1")
            .arg(controllerPosName()));
    }

    // Реверсор: каждое нажатие переключает ход 0 -> +1 -> -1 -> 0.
    // Переключение хода набранной тяги не даёт: контроллер сбрасывается в 0.
    if (edge(101, prev_ctrl_rvs) > 0)
    {
        if      (direction ==  0) direction =  1;
        else if (direction ==  1) direction = -1;
        else                      direction =  0;
        if (km_thrust_pos > 0 || km_brake_pos > 0) resetController(QString::fromUtf8("переключён реверсор"));
        Journal::instance()->info(QString("Tu10Head: reversor (cabine) -> %1").arg(direction));
    }

    // Кран машиниста 395: клик по рукоятке - ровно на 1 позицию вверх (без закольцовки).
    // Одно нажатие = одна позиция (фронт, без проскакивания). Упирается в VI.
    // I -> II -> III -> IV -> Va -> V -> VI (звуки ведёт BrakeCrane395)
    if (edge(102, prev_ctrl_brake) > 0)
    {
        if (kran395_pos < 6) setKran395(kran395_pos + 1);
    }

    // Контроллер машиниста с клавиатуры: A/D - ступени, X - быстрый сброс.
    stepControllerKeys(dt);

    // Кран вспомогательного тормоза 254: клик по рукоятке - одна ступень вверх,
    // после 4 - возврат в 0 (полный отпуск). Так мышью можно и тормозить,
    // и отпускать локомотив (раньше клик только увеличивал торможение).
    // 0 -> 1 -> 2 -> 3 -> 4 -> 0 (звуки формирует stepPneumatics по потоку)
    if (edge(103, prev_ctrl_loco) > 0)
    {
        setKran254(kran_loco >= 4 ? 0 : kran_loco + 1);
    }

    // Кран 254 с клавиатуры: [ и ] обрабатывает сам модуль kvt254
    // (LocoCrane254::stepKeysControl). Здесь не дублируем - иначе одно
    // нажатие двигало бы рукоятку на две ступени сразу.

    // Кнопки пуска и останова дизеля (моментальные - формируем импульс,
    // чтобы потерянный отпуск мыши не «залипал»). С клавиатуры: Shift+4/5.
    cab_start_button = cabValue(126);
    cab_stop_button = cabValue(127);
    cab_start = cab_start_button || getKeyState(KEY_4, 0);
    cab_stop  = cab_stop_button || getKeyState(KEY_5, 0);
    if (cab_start && !prev_start_btn) start_pulse = 1.0;
    if (cab_stop  && !prev_stop_btn)  stop_pulse  = 1.0;
    prev_start_btn = cab_start;
    prev_stop_btn  = cab_stop;
    cab_diag_button = cabValue(128);
    const bool key_diag_button = getKeyState(KEY_6);
    if ((cab_diag_button && !prev_diag_btn) || (key_diag_button && !prev_diag_btn))
        cab_diag = true;
    prev_diag_btn = cab_diag_button || key_diag_button;
    cab_rb_button = cabValue(129);

    // --- Панель №4: последовательность по инструкции ---
    // Геометрии панели в модели пока нет, поэтому тумблеры включаются
    // мышью (если появятся привязки) или с клавиатуры: Shift+7/1/2/3/4/5/6.
    // Тумблеры панели №4. Клавиши читаются без привязки к кабине
    // (как K/J/I/U/L/D), чтобы тумблеры включались из любой кабины.
    //
    // ВАЖНО: Shift+цифра - переключатель с фиксацией. Раньше состояние
    // тумблера каждый шаг вычислялось как «клавиша удерживается», и при
    // отпускании клавиши тумблер сразу выключался. Теперь по фронту нажатия
    // состояние инвертируется и сохраняется.
    {
        auto latchEdge = [this](const int key, bool &prev_key, bool &state)
        {
            const bool cur = getKeyState(key);
            if (cur && !prev_key) state = !state;
            prev_key = cur;
        };

        latchEdge(KEY_7, prev_key_7, mass_on);          // АБ «Масса»
        latchEdge(KEY_1, prev_key_1, esud_on);          // АВ «ЭСУД»
        latchEdge(KEY_2, prev_key_2, prib_panel_on);    // АВ «Приборная панель»
        latchEdge(KEY_3, prev_key_3, control_latch);    // тумблер «Управление»

        if (getKeyState(KEY_O) && !prev_klub_O)
        {
            const bool was_on = klub_powered;
            klub_power_manual = !was_on;
            klub_power_forced_off = was_on;
            if (!was_on) klub_selftest_rest = KLUB_SELFTEST_TIME;
        }
        prev_klub_O = getKeyState(KEY_O);

        auto applyCabToggle = [this, &cabValue](const int id, const int slot, bool &state)
        {
            const bool current = cabValue(id);
            if (current && !prev_cab_toggle[slot]) state = !state;
            prev_cab_toggle[slot] = current;
        };

        // Тумблеры с привязкой к модели (если появятся): крайнее положение
        // задаётся кликом мышью
        applyCabToggle(106, 0, mass_on);
        applyCabToggle(107, 1, esud_on);
        applyCabToggle(108, 2, prib_panel_on);
        applyCabToggle(109, 3, control_latch);
        const bool cab_epk_click = cabValue(124);
        cab_epk_click_edge = cab_epk_click && !prev_cab_toggle[4];
        prev_cab_toggle[4] = cab_epk_click;
        const bool cab_klub_click = cabValue(125);
        cab_klub_click_edge = cab_klub_click && !prev_cab_toggle[5];
        prev_cab_toggle[5] = cab_klub_click;

        static const int azv_control_ids[16] = {
            110, 111, 113, 114, 115, 116, 117, 118,
            119, 120, 121, 122, 123, 132, 133, 134
        };
        for (int i = 0; i < 16; ++i)
        {
            const bool pressed = cabValue(azv_control_ids[i]);
            if (pressed && !prev_azv[i])
            {
                azv_on[i] = !azv_on[i];
                azv_click_edge = true;
                Journal::instance()->info(QString::fromUtf8("Tu10Head: АЗВ %1 %2")
                    .arg(i + 1)
                    .arg(azv_on[i] ? QString::fromUtf8("включён") : QString::fromUtf8("отключён")));
            }
            prev_azv[i] = pressed;
        }
        // The shared edge is consumed by the normal O-key handler later in this frame.

        cab_diag = cabValue(112) || cabValue(128) || getKeyState(KEY_6);

        // Автотест: если клавиши всех тумблеров нажаты одновременно (Shift+7
        // +Shift+1+Shift+2+Shift+3), это диагностический сигнал вставки -
        // переключатели сразу переводятся во включённое положение.
        // Одиночное нажатие Shift+1/2/3 иногда не доходит до симулятора при
        // быстрой последовательности, поэтому для проверки можно нажать все.
        // Возврат в исходное состояние - клавиша Y (сброс тумблеров панели).
        if ((getKeyState(KEY_7) && getKeyState(KEY_1) && getKeyState(KEY_2) && getKeyState(KEY_3)) ||
            (mass_on && esud_on && prib_panel_on && control_latch))
        {
            mass_on = esud_on = prib_panel_on = control_latch = true;
        }

        // Y - сброс тумблеров панели (только АБ, ЭСУД, Приборы, Управление).
        // Служебная страница КЛУБ-У «Ф» перенесена на клавишу N (см.
        // stepKlubKeyboard), чтобы Y не конфликтовал с командой пульта.
        {
            static bool prev_Y = false;
            const bool cur_Y = getKeyState(KEY_Y);
            if (cur_Y && !prev_Y)
            {
                mass_on = esud_on = prib_panel_on = control_latch = false;
                Journal::instance()->info(QString::fromUtf8(
                    "Tu10Head: сброс тумблеров панели (Y)"));
            }
            prev_Y = cur_Y;
        }

        // Отладочный быстрый пуск (клавиша X, если разрешён конфигом сценария):
        // поднимает дизель и давление без ручной цепочки - для проверки движения.
        {
            static bool prev_X = false;
            const bool cur_X = getKeyState(KEY_X);
            if (cur_X && !prev_X)
            {
                if (quick_start_enabled && diesel)
                {
                    mass_on = esud_on = prib_panel_on = control_latch = true;
                    diag_ready = true;
                    diesel->setStopCommand(false);
                    diesel->setStartCommand(true);
                    main_res_pressure = qMax(main_res_pressure, 0.84);
                    brake_line_pressure = qMax(brake_line_pressure, 0.50);
                    Journal::instance()->info(QString::fromUtf8(
                        "Tu10Head: быстрый пуск (X) - дизель и тормоза в работе"));
                }
                else
                {
                    Journal::instance()->info(QString::fromUtf8(
                        "Tu10Head: быстрый пуск (X) выключен в конфиге сценария"));
                }
            }
            prev_X = cur_X;
        }
    }

    // «Управление» работает только при включённых «Массе» и «ЭСУД»
    control_on = control_latch && mass_on && esud_on && azv_on[0] && azv_on[1];

    // Клавиатура КЛУБ-У
    stepKlubKeys(dt);
}

//------------------------------------------------------------------------------
// Поездные характеристики КЛУБ-У: табл. 3.3.2.2 инструкции.
// Вводятся кнопкой «Л», значение меняется цифрами, «+»/«-», «>0<» обнуляет,
// «▼» вводит параметр и переходит к следующему, «ВК» подтверждает весь ввод.
//------------------------------------------------------------------------------
struct KlubParamDef
{
    const char *name;   // наименование параметра (UTF-8)
    int         max;    // верхняя граница диапазона
    int         digits; // знаков в поле ввода
};

static const KlubParamDef KLUB_PARAMS[5] =
{
    { "НОМЕР МАШИНИСТА", 99999, 5 },
    { "НОМЕР ПОЕЗДА",     99999, 5 },
    { "ДЛИНА В ОСЯХ",       500, 3 },
    { "ДЛИНА В ВАГОНАХ",    150, 3 },
    { "МАССА ПОЕЗДА, Т",  10000, 5 },
};

//------------------------------------------------------------------------------
// Категории поезда (кнопки «+»/«-» на значении «НОМЕР ПОЕЗДА»).
// Название не длиннее 8 символов - оно выводится в строке станции БИЛ.
//------------------------------------------------------------------------------
struct KlubCategoryDef
{
    const char *name;   // UTF-8, до 8 символов
    double      v_max;  // конструкционное ограничение категории, км/ч
};

static const KlubCategoryDef KLUB_CATEGORIES[3] =
{
    { "ПАСС",   60.0 },
    { "ГРУЗ",   50.0 },
    { "МАНЕВР", 40.0 },
};

// Конструкционное ограничение КЛУБ-У для ТУ10 (50 км/ч) используется
// как предел Vдоп, если характеристики поезда ещё не подтверждены «ВК».

//------------------------------------------------------------------------------
// Клавиатурные дубли кнопок пульта БИЛ-УТ.
//
// Используются свободные клавиши основной раскладки; занятые другими
// органами кабины (F - ЭПК/самоконтроль, C - РБ/обнуление, X - быстрый пуск,
// L, D, I, U, J, M, P, Q, E, Z) не трогаем. Цифры и «+»/«-» набираются
// на цифровой клавиатуре (numpad), см. stepCabControls.
//------------------------------------------------------------------------------
void Tu10Head::stepKlubKeyboard(double dt)
{
    if (!klub_powered) return;
    if (klub_keys_warmup > 0.0) return;

    // Режим «Ф»: служебная страница на БИЛ гаснет по таймеру.
    if (klub_func_page != 0)
    {
        klub_func_rest -= dt;
        if (klub_func_rest <= 0.0)
        {
            klub_func_page = 0;
            klub_func_rest = 0.0;
            Journal::instance()->info("Tu10Head KLUB: страница «Ф» закрыта");
        }
    }

    // Клавиша L, ▼ (Page Down), ▲ (Page Up), РМП (J), К20 (U), ОТМ (P), ОС (Q), >0< (Delete)
    // обрабатываются в stepCabControls - здесь их повторно не трогаем, иначе
    // одно нажатие срабатывает дважды (ввод/переход через поле).
    // Повторная обработка «Л» (вход/выход из режима характеристик) живёт там же.

    // «П» - номер пути (клавиатура: клавиша H, свободна от органов кабины).
    const bool cur_H = getKeyState(KEY_H);
    if (cur_H && !prev_klub_H) onKlubKey(162);
    prev_klub_H = cur_H;

    // «К» - бдительность КЛУБ-У: клавиша B занята экстренным торможением
    // краном 395 (stepKeysControl), поэтому подтверждение - клавишей K
    // (onKlubKey(166)) и РБ (C), без конфликта с тормозами.

    // «Ф» - служебная страница параметров (клавиатура: клавиша N).
    // Y занята командой сброса тумблеров панели, поэтому здесь - N.
    // Самоконтроль индикации по клавише F конфликтует с ЭПК - выполняется
    // кнопкой пульта мышью (ID 175).
    const bool cur_N = getKeyState(KEY_N);
    if (cur_N && !prev_klub_Y) onKlubKey(168);
    prev_klub_Y = cur_N;

    // «ВК» - подтверждение ввода (клавиатура: Enter и NumPad Enter).
    const bool cur_Enter = getKeyState(KEY_Return) || getKeyState(KEY_KP_Enter);
    if (cur_Enter && !prev_klub_Enter) onKlubKey(164);
    prev_klub_Enter = cur_Enter;

    // «И» - кассета (клавиша M).
    const bool cur_M = getKeyState(KEY_M);
    if (cur_M && !prev_klub_M) onKlubKey(165);
    prev_klub_M = cur_M;

    // «>|0|<» - отмена набора (клавиша Backspace и NumPad 0).
    const bool cur_Bksp = getKeyState(KEY_BackSpace);
    if (cur_Bksp && !prev_klub_Bksp) onKlubKey(176);
    prev_klub_Bksp = cur_Bksp;

    const bool cur_Kp0 = getKeyState(KEY_KP_0);
    if (cur_Kp0 && !prev_klub_Kp0) onKlubKey(176);
    prev_klub_Kp0 = cur_Kp0;
}


//------------------------------------------------------------------------------
// Клавиатура КЛУБ-У (БИЛ-УТ): ID 150..175 из tu10-cabine1.xml.
//
// Назначение клавиш по приложению 3 инструкции КЛУБ-У:
//   0..9        - набор числа
//   + / -       - увеличить/уменьшить набранное число
//   П           - режим ввода номера пути
//   Л           - чтение и ввод поездных характеристик (табл. 3.3.2.2)
//   К           - проверка бдительности (РБ)
//   ВК          - подтверждение ввода (ВК)
//   И           - значок кассеты
//   РМП         - выбор режима «Поездной / Маневровый» (на стоянке)
//   ПОВТОР      - повтор: короткое мигание зелёных ячеек
//   ОТМ         - направление «прямо/бок»
//   ОС          - отмена действующего ограничения
//   К20         - Vдоп 20 км/ч при сигналах «КЖ» и «К»
//   >О<         - обнуление значения текущего параметра
//   ▼ / ▲       - ввод параметра и переход к следующему / предыдущему
//   F           - самоконтроль индикации (все ячейки на 2 с)
//------------------------------------------------------------------------------
void Tu10Head::stepKlubKeys(double dt)
{
    if (klub_flash_timer > 0.0)
    {
        klub_flash_timer = qMax(0.0, klub_flash_timer - dt);
    }

    if (control_inputs.empty()) return;

    auto keyValue = [this](const int id) -> bool
    {
        for (const auto &cab : control_inputs)
        {
            if (cab.value(id, 0.0f) > 0.5f) return true;
        }
        return false;
    };

    // При старте io-контроллер отдаёт состояние кнопок с прошлой сессии.
    // Первые 2 с только запоминаем состояние, иначе модуль примет его
    // за нажатие и, например, сам переключит режим П/М.
    if (klub_keys_warmup > 0.0)
    {
        klub_keys_warmup = qMax(0.0, klub_keys_warmup - dt);
        for (int i = 0; i < 26; ++i) prev_klub_keys[i] = keyValue(150 + i);
        return;
    }

    for (int i = 0; i < 26; ++i)
    {
        const int id = 150 + i;
        const bool cur = keyValue(id);

        if (cur && !prev_klub_keys[i])
        {
            onKlubKey(id);
        }

        prev_klub_keys[i] = cur;
    }
}

//------------------------------------------------------------------------------
// Применить или отменить введённые поездные характеристики.
//------------------------------------------------------------------------------
void Tu10Head::klubApplyParams()
{
    Journal *j = Journal::instance();

    // Незавершённый ввод отменяем и возвращаем последние подтверждённые
    // значения (в режиме «Л» поля могут быть изменены, но не подтверждены).
    if (klub_entry >= 0)
    {
        const int v = klub_input.isEmpty() ? 0 : klub_input.toInt();
        klub_param[klub_entry] = qBound(0, v, KLUB_PARAMS[klub_entry].max);
        klub_entry = -1;
        klub_input.clear();
        klub_entry_fresh = true;
    }

    if (klub_param[1] <= 0)
    {
        // № поезда не введён - сохраняем прежнее подтверждение.
        j->info("Tu10Head KLUB: «ВК» без номера поезда - характеристики не приняты");
        return;
    }

    // № машиниста при загрузке КЛУБ-У может быть пустым (0) - это нормально,
    // его можно ввести повторно через «Л» при необходимости.
    klub_train_set = true;
    klub_param_dirty = false;
    // Признак подтверждения именно кнопкой «ВК»: по нему HUD засчитывает
    // этап «Настроить КЛУБ-У» (0 осей, 0 вагонов, 0 т состава).
    klub_entry_vk = true;

    j->info(QString("Tu10Head KLUB: «ВК» - характеристики приняты: № поезда %1, "
                    "категория %2, оси %3, вагоны %4, масса %5 т")
            .arg(klub_param[1])
            .arg(QString::fromUtf8(KLUB_CATEGORIES[klub_category].name))
            .arg(klub_param[2])
            .arg(klub_param[3])
            .arg(klub_param[4]));

    if (klubSetupDone())
    {
        j->info("Tu10Head KLUB: настройка для следования резервом выполнена");
    }
    else
    {
        j->info("Tu10Head KLUB: для одиночного тепловоза резервом укажите "
                "0 осей, 0 вагонов и массу состава 0 т");
    }
}

//------------------------------------------------------------------------------
// Поездные характеристики подтверждены «ВК» и описывают одиночный тепловоз
// резервом: № поезда задан, 0 осей, 0 вагонов, 0 т прицепного состава.
//------------------------------------------------------------------------------
bool Tu10Head::klubSetupDone() const
{
    return klub_train_set && klub_entry_vk &&
           (klub_param[1] > 0) &&
           (klub_param[2] == 0) &&
           (klub_param[3] == 0) &&
           (klub_param[4] == 0);
}

//------------------------------------------------------------------------------
// Ограничение Vдоп по введённым поездным характеристикам и категории.
// Если характеристики не подтверждены «ВК» - 0 (по категории не ограничиваем).
//------------------------------------------------------------------------------
double Tu10Head::klubParamSpeedLimit() const
{
    // До подтверждения «ВК» действует конструкционное ограничение ТУ10.
    if (!klub_train_set) return KLUB_MAX_SPEED_KMH;
    return KLUB_CATEGORIES[klub_category].v_max;
}

//------------------------------------------------------------------------------
void Tu10Head::onKlubKey(int id)
{
    Journal *j = Journal::instance();

    // Без питания КЛУБ-У кнопки панели не обрабатываются.
    if (!klub_powered) return;

    j->info(QString("Tu10Head KLUB: кнопка ID %1, набрано '%2'").arg(id).arg(klub_input));

    // Режим «Ф» - служебная страница; любая кнопка пульта закрывает её.
    if (klub_func_page != 0 && id != 168)
    {
        klub_func_page = 0;
        klub_func_rest = 0.0;
    }

    // Цифры 0..9 (ID 150..159 идут в порядке клавиатуры: 5 6 7 8 9 0 1 2 3 4)
    static const char DIGITS[] = "5678901234";
    if (id >= 150 && id <= 159)
    {
        const QLatin1Char digit(DIGITS[id - 150]);

        // Ввод поправки координаты (кнопка «К»).
        if (klub_coord_mode != 0)
        {
            if (klub_coord_fresh || klub_coord_input.isEmpty())
            {
                klub_coord_input = QString(digit);
                klub_coord_fresh = false;
            }
            else if (klub_coord_input.size() < 4)
            {
                klub_coord_input.append(digit);
            }
            return;
        }

        // В режиме «Л» цифры набирают значение параметра.
        if (klub_entry >= 0)
        {
            const int max_digits = KLUB_PARAMS[klub_entry].digits;
            if (klub_entry_fresh || klub_input.isEmpty())
            {
                klub_input = QString(digit);
                klub_entry_fresh = false;
            }
            else if (klub_input.size() < max_digits)
            {
                klub_input.append(digit);
            }
            klub_param_dirty = true;
            return;
        }

        // В режиме «П» цифры набирают номер пути.
        if (klub_route_number >= 0 && klub_input.size() < 3)
        {
            if (klub_input.size() >= 3) klub_input.remove(0, 1);
            klub_input.append(digit);
            return;
        }

        if (klub_input.size() >= 4) klub_input.remove(0, 1);
        klub_input.append(digit);
        return;
    }

    int value = klub_input.isEmpty() ? 0 : klub_input.toInt();

    switch (id)
    {
    case 160:   // +
        if (klub_coord_mode != 0)
        {
            value = klub_coord_input.isEmpty() ? 0 : klub_coord_input.toInt();
            klub_coord_input = QString::number(value + 1);
            klub_coord_fresh = false;
            break;
        }
        if (klub_entry >= 0)
        {
            // На значении «НОМЕР ПОЕЗДА» «+»/«-» выбирают категорию поезда.
            if (klub_entry == 1)
            {
                klub_category = qMin(2, klub_category + 1);
                klub_param_dirty = true;
                j->info(QString("Tu10Head KLUB: категория поезда - %1")
                        .arg(QString::fromUtf8(KLUB_CATEGORIES[klub_category].name)));
                break;
            }
            // «+» на остальных параметрах (длина, масса) - шаг 5, как у
            // реального пульта: 0, 5, 10, ...; цифры набирают точное значение.
            klub_input = QString::number(qMin(KLUB_PARAMS[klub_entry].max,
                                              (value / 5) * 5 + 5));
            klub_entry_fresh = false;
            klub_param_dirty = true;
        }
        else
        {
            klub_input = QString::number(value + 1);
        }
        break;

    case 161:   // -
        if (klub_coord_mode != 0)
        {
            value = klub_coord_input.isEmpty() ? 0 : klub_coord_input.toInt();
            klub_coord_input = QString::number(qMax(0, value - 1));
            klub_coord_fresh = false;
            break;
        }
        if (klub_entry >= 0)
        {
            if (klub_entry == 1)
            {
                klub_category = qMax(0, klub_category - 1);
                klub_param_dirty = true;
                j->info(QString("Tu10Head KLUB: категория поезда - %1")
                        .arg(QString::fromUtf8(KLUB_CATEGORIES[klub_category].name)));
                break;
            }
            klub_input = QString::number(qMax(0, ((value + 4) / 5) * 5 - 5));
            klub_entry_fresh = false;
            klub_param_dirty = true;
        }
        else
        {
            klub_input = QString::number(qMax(0, value - 1));
        }
        break;

    case 162:   // П - режим ввода номера пути
        if (klub_entry >= 0)
        {
            j->info("Tu10Head KLUB: «П» недоступна в режиме ввода характеристик");
            break;
        }
        klub_coord_mode = 0;
        klub_route_number = -1;         // -1 - режим ввода номера пути
        klub_input.clear();
        j->info("Tu10Head KLUB: режим ввода номера пути");
        break;

    case 163:   // Л - чтение и ввод поездных характеристик (п. 3.3.2.2)
        if (klub_entry >= 0)
        {
            // Повторное «Л» завершает и подтверждает ввод.
            klubApplyParams();
            j->info("Tu10Head KLUB: выход из режима поездных характеристик");
        }
        else
        {
            // Ввод всегда начинается с первого поля (№ машиниста), а не с
            // последнего подтверждённого значения: поля при загрузке нулевые.
            klub_coord_mode = 0;
            klub_entry = 0;
            klub_entry_fresh = true;
            klub_input = QString::number(klub_param[0]);
            klub_param_dirty = false;
            j->info(QString("Tu10Head KLUB: поездные характеристики - %1 = %2")
                    .arg(QString::fromUtf8(KLUB_PARAMS[0].name))
                    .arg(klub_param[0]));
        }
        break;

    case 164:   // ВК - подтверждение ввода
        if (klub_coord_mode != 0)
        {
            const int v = klub_coord_input.isEmpty() ? 0 : klub_coord_input.toInt();
            if (klub_coord_mode == 1)
            {
                // Набраны километры: поправка считается относительно
                // текущего километра, набранные км становятся новыми.
                const double cur_km = getTrainCoord() / 1000.0;
                const double whole_km = qFloor(cur_km);
                klub_coord_offset = (whole_km + v - cur_km) * 1000.0;
                j->info(QString("Tu10Head KLUB: координата - км %1")
                        .arg(v));
                klub_coord_mode = 2;
                klub_coord_input.clear();
                klub_coord_fresh = true;
            }
            else
            {
                klub_coord_offset += v;
                j->info(QString("Tu10Head KLUB: координата - поправка %1 м (итого %2 км)")
                        .arg(v)
                        .arg((getTrainCoord() + klub_coord_offset) / 1000.0, 0, 'f', 3));
                klub_coord_mode = 0;
                klub_coord_input.clear();
            }
            break;
        }

        if (klub_entry >= 0)
        {
            // «ВК» сохраняет текущее значение и завершает весь ввод.
            klubApplyParams();
        }
        else if (klub_route_number == -1)
        {
            klub_route_number = klub_input.isEmpty() ? 0 : klub_input.toInt();
            klub_input.clear();
            j->info(QString("Tu10Head KLUB: номер пути %1").arg(klub_route_number));
        }
        else if (klub_signal == 0 && !klub_ind_m)
        {
            // Сигнал «К» - выключение и переход на «Б».
            klub_vk = true;
            j->info("Tu10Head KLUB: сигнал «К» выключен, переход на «Б» (Vдоп 40)");
        }
        else
        {
            j->info("Tu10Head KLUB: «ВК» без вводимых данных");
        }
        break;

    case 165:   // И - значок кассеты
        klub_cassette = !klub_cassette;
        j->info(QString("Tu10Head KLUB: кассета = %1").arg(klub_cassette));
        break;

    case 166:   // К - бдительность (РБ), иначе поправка координаты
        // При активной проверке/автостопе КЛУБ-У кнопка «К» работает как РБ:
        // снимает проверку на ходу и отпускает автостоп на стоянке.
        if (klub_check_active || klub_autostop || klub_auto_brake)
        {
            confirmVigilance();
            break;
        }
        if (klub_entry >= 0)
        {
            j->info("Tu10Head KLUB: «К» недоступна в режиме ввода характеристик");
            break;
        }
        if (klub_coord_mode == 0)
        {
            klub_route_number = 0;
            klub_coord_mode = 1;
            klub_coord_input.clear();
            klub_coord_fresh = true;
            j->info("Tu10Head KLUB: ввод координаты - наберите километры и нажмите «ВК»");
        }
        else
        {
            klub_coord_mode = 0;
            klub_coord_input.clear();
            j->info("Tu10Head KLUB: ввод координаты отменён");
        }
        break;

    case 167:   // РМП - режим «Поездной / Маневровый», только на стоянке
        if (qAbs(velocity) * 3.6 > 1.0)
        {
            j->info("Tu10Head KLUB: режим движения меняется только на стоянке");
            break;
        }
        klub_ind_m = !klub_ind_m;
        klub_ind_p = !klub_ind_m;
        klub_k20 = false;
        klub_vk = false;
        klub_prev_signal = -1;
        klub_prev_alsn = -1;
        klub_band = -1;
        klub_next_check = 0.0;
        j->info(QString("Tu10Head KLUB: режим %1")
                .arg(klub_ind_m ? "маневровый (М)" : "поездной (П)"));
        break;

    case 168:   // Ф - служебная страница параметров (повтор кнопки «ПОВТОР»)
        klub_func_page = (klub_func_page == 0) ? 1 : 0;
        klub_func_rest = (klub_func_page != 0) ? 6.0 : 0.0;
        klub_flash_timer = 0.6;
        j->info(QString("Tu10Head KLUB: страница «Ф» %1")
                .arg(klub_func_page ? "открыта" : "закрыта"));
        break;

    case 169:   // ОТМ - направление «прямо/бок»
        klub_side = !klub_side;
        j->info(QString("Tu10Head KLUB: направление %1")
                .arg(klub_side ? "бок" : "прямо"));
        break;

    case 170:   // ОС - отмена действующего ограничения
        klub_k20 = false;
        klub_limit_offset = 0;
        klub_coord_offset = 0.0;
        klub_input.clear();
        j->info("Tu10Head KLUB: ограничение отменено");
        break;

    case 171:   // К20 - проезд светофора с запрещающим при «КЖ»/«К»
        if (klub_signal == 0 || klub_signal == 1)
        {
            klub_k20 = true;
            j->info("Tu10Head KLUB: «К20» - Vдоп 20 км/ч");
        }
        else
        {
            j->info("Tu10Head KLUB: «К20» действует при сигналах «КЖ» и «К»");
        }
        break;

    case 172:   // >О< - обнуление значения текущего параметра
        if (klub_coord_mode != 0)
        {
            klub_coord_input = "0";
            klub_coord_fresh = false;
            break;
        }
        if (klub_entry >= 0)
        {
            klub_input = "0";
            klub_entry_fresh = false;
            klub_param_dirty = true;
            j->info("Tu10Head KLUB: значение параметра обнулено");
        }
        else
        {
            klub_input.clear();
            klub_route_number = 0;
        }
        break;

    case 173:   // ▼ - ввод параметра и переход к следующему
        if (klub_entry >= 0)
        {
            const int v = qBound(0, value, KLUB_PARAMS[klub_entry].max);
            klub_param[klub_entry] = v;
            j->info(QString("Tu10Head KLUB: %1 = %2")
                    .arg(QString::fromUtf8(KLUB_PARAMS[klub_entry].name)).arg(v));

            if (klub_entry < 4)
            {
                ++klub_entry;
                klub_entry_fresh = true;
                klub_input = QString::number(klub_param[klub_entry]);
                j->info(QString("Tu10Head KLUB: следующий параметр - %1 = %2")
                        .arg(QString::fromUtf8(KLUB_PARAMS[klub_entry].name))
                        .arg(klub_param[klub_entry]));
            }
            else
            {
                // Последнее поле (масса состава) введено: остаёмся в режиме
                // «Л» и ждём подтверждения кнопкой «ВК». Этап настройки
                // засчитывается только по «ВК», а не по «▼».
                j->info("Tu10Head KLUB: все поля введены - подтвердите кнопкой «ВК»");
            }
        }
        else
        {
            klub_limit_offset += 5;
            j->info(QString("Tu10Head KLUB: следующее ограничение %1 км/ч")
                    .arg(QString::number(klub_limit_offset)));
        }
        break;

    case 174:   // ▲ - предыдущий параметр (в режиме «Л»)
        if (klub_entry >= 0)
        {
            const int v = qBound(0, value, KLUB_PARAMS[klub_entry].max);
            klub_param[klub_entry] = v;
            if (klub_entry > 0) --klub_entry;
            klub_entry_fresh = true;
            klub_input = QString::number(klub_param[klub_entry]);
            j->info(QString("Tu10Head KLUB: параметр - %1 = %2")
                    .arg(QString::fromUtf8(KLUB_PARAMS[klub_entry].name))
                    .arg(klub_param[klub_entry]));
        }
        else
        {
            klub_limit_offset -= 5;
            j->info(QString("Tu10Head KLUB: следующее ограничение %1 км/ч")
                    .arg(QString::number(klub_limit_offset)));
        }
        break;

    case 175:   // F - самоконтроль индикации
        klub_flash_timer = 2.0;
        j->info("Tu10Head KLUB: самоконтроль индикации");
        break;

    case 176:   // >|0|< - отмена набора (клавиатура: Backspace / NumPad 0)
        // Выход из режима ввода без сохранения: в режиме «Л» - отмена
        // ввода характеристик, в режиме «К» - отмена поправки координаты.
        if (klub_entry >= 0)
        {
            klub_entry = -1;
            klub_input.clear();
            klub_entry_fresh = true;
            klub_param_dirty = false;
            j->info("Tu10Head KLUB: ввод характеристик отменён");
        }
        else if (klub_coord_mode != 0)
        {
            klub_coord_mode = 0;
            klub_coord_input.clear();
            j->info("Tu10Head KLUB: ввод координаты отменён");
        }
        else
        {
            klub_input.clear();
            klub_route_number = 0;
        }
        break;

    default:
        break;
    }
}

//------------------------------------------------------------------------------
// Предел скорости для КЛУБ-У: ограничение по маршруту, но не выше
// конструкционной скорости ТУ10. Если карта маршрута молчит - 50 км/ч.
//------------------------------------------------------------------------------
double Tu10Head::klubSpeedLimit() const
{
    double v_limit = 0.0;
    if (speedmap) v_limit = speedmap->getCurrentLimit();

    if (v_limit <= 0.0 || v_limit > KLUB_MAX_SPEED_KMH)
    {
        v_limit = KLUB_MAX_SPEED_KMH;
    }

    // Участок подхода к станции назначения: за trip_approach_distance_m до
    // цели КЛУБ-У реально ограничивает Vдоп до 20 км/ч (а не только голосом).
    const double remaining = trip_target_distance_m - trip_distance_m;
    if (trip_dsp_cleared && !trip_completed && remaining <= trip_approach_distance_m)
    {
        v_limit = qMin(v_limit, qMax(1.0, trip_approach_speed_kmh));
    }

    return v_limit;
}

//------------------------------------------------------------------------------
// «Старшинство» сигнала БИЛ: чем больше, тем более запрещающий.
//------------------------------------------------------------------------------
static int klubSignalRank(const int sig)
{
    switch (sig)
    {
    case 0: return 4;   // К
    case 1: return 3;   // КЖ
    case 2: return 2;   // Ж
    case 3: return 1;   // З
    default: return 0;  // Б
    }
}

//------------------------------------------------------------------------------
// Группа интервалов периодических проверок:
//   2 - 30..40 с, 4 - 60..90 с, -1 - проверки не производятся.
//------------------------------------------------------------------------------
static int klubBandFor(const int sig, const bool maneuver,
                       const double v_kmh, const double v_tsel)
{
    if (maneuver) return 4;                     // п. 5.7.3
    switch (sig)
    {
    case 0:                                     // «К»
    case 1: return 2;                           // «КЖ»
    case 2: return (v_kmh > v_tsel) ? 2 : -1;   // «Ж» (п. 5.5.2.3)
    case 4: return 4;                           // «Б» (п. 5.5.5.3)
    default: return -1;                         // «З» — проверок нет
    }
}

//------------------------------------------------------------------------------
// КЛУБ-У: контроль скорости и проверка бдительности по инструкции.
//
// Сигналы БИЛ: «К», «КЖ», «Ж», «З», «Б»; для каждого свои Vдоп и Vцел
// (табл. 3.3.4.2). При превышении Vдоп на 1 км/ч раздаётся свисток ЭПК,
// и если за 6 ± 0,5 с скорость не снижена — экстренное торможение
// (п. 5.5.1.2).
//
// Проверки бдительности: однократные (смена сигнала на более запрещающий,
// трогание при «К», «КЖ», «Б») и периодические. Интервалы: «Ж» (при
// превышении Vцел), «КЖ», «К» — 30-40 с; «Б» и маневровый режим — 60-90 с;
// при «З» проверки не производятся (п. 5.4, 5.5, 5.7). На РБ даётся
// 6 ± 0,5 с, для периодической после этого — свисток ЭПК и ещё 6 с на РБС,
// затем экстренное торможение.
//
// Трогание: если контроллер в тяговой позиции, а движения нет 70 с —
// срыв ЭПК (п. 5.3.1).
//------------------------------------------------------------------------------
void Tu10Head::stepKlubSafety(const double dt)
{
    Journal *j = Journal::instance();

    // Без питания КЛУБ-У контроль скорости, бдительности и ЭПК не работают.
    if (!klub_powered)
    {
        // Гасим свисток и сбрасываем отсчёты, чтобы при включении не сработало
        // «догоняющее» автоторможение по времени, накопленному без питания.
        klub_whistle = false;
        klub_check_active = false;
        klub_check_horn = false;
        klub_traction_timer = 0.0;
        klub_moving = (qAbs(velocity) * 3.6) > 1.0;
        return;
    }

    const double v_kmh = qAbs(velocity) * 3.6;

    // --- 1. Сигнал локомотивного светофора и режим движения ---
    // Показания АЛСН привязаны к разрешению ДСП и фазе рейса:
    //   до разрешения ДСП (маршрут/светофоры закрыты) — «К» (красный);
    //   после разрешения до участка подхода — «З» (зелёный);
    //   на подходе к станции назначения — «Ж» (жёлтый, Vдоп=20 км/ч);
    //   после прибытия (trip_completed) — «К» (красный).
    // Карта АЛСН из топологии (жёлтый 50 Гц на всём старте) больше не
    // заменяет логику разрешения и движения поезда.
    int alsn = 4;                                   // «Б» (белый)
    if (!trip_dsp_cleared)
    {
        alsn = 0;                                   // «К» — разрешения ДСП нет
    }
    else if (trip_completed)
    {
        alsn = 0;                                   // «К» — рейс завершён
    }
    else if ((trip_target_distance_m - trip_distance_m) <= trip_approach_distance_m)
    {
        alsn = 2;                                   // «Ж» — подход к станции, Vдоп 20
    }
    else
    {
        alsn = 3;                                   // «З» — маршрут открыт
        if (alsn_coil && alsn_coil->getFrequency() > 0.0)
        {
            const int coil_code = static_cast<int>(alsn_coil->getCode());
            // Сохраняем жёлтый/жёлто-красный код топологии только если
            // он запрещающий: зелёный не может быть хуже разрешённого.
            if (coil_code == 0 || coil_code == 1 || coil_code == 2)
                alsn = coil_code;
        }
    }

    // Ручные разрешения («ВК», «К20») действуют до смены сигнала АЛС.
    if (klub_prev_alsn >= 0 && alsn != klub_prev_alsn)
    {
        klub_vk = false;
        if (alsn == 2 || alsn == 3) klub_k20 = false;
    }
    klub_prev_alsn = alsn;

    int sig = alsn;                                 // «ВК»: с «К» на «Б»
    if (!klub_ind_m && klub_vk && alsn == 0) sig = 4;
    klub_signal = sig;

    // --- 2. Допустимая и целевая скорости (табл. 3.3.4.2) ---
    const double v_route = klubSpeedLimit();
    double v_dop = v_route;
    double v_tsel = v_route;

    if (klub_ind_m)
    {
        v_dop = v_tsel = KLUB_MANEUVER_KMH;         // п. 5.7.1
    }
    else
    {
        switch (sig)
        {
        case 0:                                     // «К»
            v_tsel = 0.0;
            v_dop = 20.0;
            break;

        case 1:                                     // «КЖ»: Vцел 20, Vдоп от Vжел
            v_tsel = 20.0;
            {
                double dist = 0.0;
                if (speedmap) dist = speedmap->getNextLimitDistance();
                if (dist <= 0.0 && alsn_coil) dist = alsn_coil->getNextSignalDistance();
                if (dist > 0.0)
                {
                    const double k = qBound(0.0, dist / 300.0, 1.0);
                    v_dop = 20.0 + (v_route - 20.0) * k;
                }
            }
            break;

        case 4:                                     // «Б»
            v_dop = v_tsel = KLUB_VBEL_KMH;
            break;

        default:                                    // «Ж», «З»
            break;
        }
        if (klub_k20 && (sig == 0 || sig == 1)) v_dop = 20.0;   // кнопка «К20»
    }
    // Ограничение по введённым характеристикам (категория поезда):
    // действует только в поездном режиме и после подтверждения «ВК».
    if (!klub_ind_m)
    {
        const double v_param = klubParamSpeedLimit();
        if (v_param > 0.0)
        {
            v_dop = qMin(v_dop, v_param);
            v_tsel = qMin(v_tsel, v_param);
        }
    }

    klub_v_dop = v_dop;
    klub_v_tsel = v_tsel;

    // --- 3. Превышение Vдоп: свисток ЭПК, через 6 с — экстренное ---
    if (!klub_autostop && v_kmh > v_dop + KLUB_WHISTLE_OVER)
    {
        if (!klub_whistle)
        {
            klub_whistle = true;
            klub_whistle_rest = KLUB_CHECK_TIMEOUT;
            j->info(QString("Tu10Head KLUB: превышение Vдоп на %1 км/ч - свисток ЭПК")
                    .arg(v_kmh - v_dop, 0, 'f', 1));
        }
        klub_whistle_rest -= dt;
        if (klub_whistle_rest <= 0.0)
        {
            klub_whistle = false;
            klubEmergency("скорость не снижена после свистка ЭПК");
        }
    }
    else if (klub_whistle)
    {
        klub_whistle = false;
        j->info("Tu10Head KLUB: скорость снижена - свисток ЭПК прекращён");
    }

    // Тормоз после снятия автостопа отпускается плавно.
    if (!klub_auto_brake && klub_brake > 0.0)
    {
        klub_brake = qMax(0.0, klub_brake - 0.4 * dt);
    }

    // --- 4. Проверка бдительности (п. 5.4) ---
    const bool moving = v_kmh > 1.0;

    // 4.1 Однократная при смене сигнала на более запрещающий.
    if (!klub_check_active && !klub_autostop && moving && klub_prev_signal >= 0 &&
        klubSignalRank(sig) > klubSignalRank(klub_prev_signal))
    {
        klubStartCheck(false);
    }
    klub_prev_signal = sig;

    // 4.2 Однократная при трогании при «К», «КЖ», «Б» (п. 5.3.2);
    //     в маневровом режиме отменена (п. 5.7.2).
    if (moving && !klub_moving && !klub_ind_m && !klub_check_active && !klub_autostop &&
        (sig == 0 || sig == 1 || sig == 4))
    {
        klubStartCheck(false);
    }
    klub_moving = moving;

    // 4.3 Периодические проверки: интервал зависит от сигнала и режима.
    const int band = klubBandFor(sig, klub_ind_m, v_kmh, v_tsel);
    if (!moving || klub_autostop || band < 0)
    {
        klub_band = -1;
        klub_next_check = 0.0;
    }
    else if (!klub_check_active)
    {
        if (band != klub_band)
        {
            klub_band = band;
            klub_next_check = klubRandomInterval(band);
        }
        klub_next_check -= dt;
        if (klub_next_check <= 0.0)
        {
            klubStartCheck(true);
        }
    }

    // 4.4 Отсчёт времени на ответ; для периодической — свисток и ещё 6 с.
    if (klub_check_active)
    {
        klub_check_rest -= dt;
        if (klub_check_rest <= 0.0)
        {
            if (!klub_check_single && !klub_check_horn)
            {
                klub_check_horn = true;
                klub_check_rest = KLUB_CHECK_TIMEOUT;
                j->info("Tu10Head KLUB: бдительность не подтверждена - свисток ЭПК");
            }
            else
            {
                const bool single = klub_check_single;
                klub_check_active = false;
                klub_check_horn = false;
                klubEmergency(single
                    ? "однократная проверка бдительности не подтверждена"
                    : "бдительность не подтверждена");
            }
        }
    }

    // --- 5. Контроль трогания: 70 с в тяге без движения (п. 5.3.1) ---
    if (!klub_autostop && km_thrust_pos > 0 && traction_level > 0.02 && v_kmh < 1.0)
    {
        klub_traction_timer += dt;
        if (klub_traction_timer >= KLUB_START_TIMEOUT)
        {
            klub_traction_timer = 0.0;
            klubEmergency("трогание не начато за 70 с");
        }
    }
    else
    {
        klub_traction_timer = 0.0;
    }

    if (klub_autostop)
    {
        klub_brake = 1.0;
        klub_auto_brake = true;
    }
}

//------------------------------------------------------------------------------
// Начать проверку бдительности: однократную или периодическую.
//------------------------------------------------------------------------------
void Tu10Head::klubStartCheck(const bool periodic)
{
    klub_check_active = true;
    klub_check_single = !periodic;
    klub_check_horn = false;
    klub_check_rest = KLUB_CHECK_TIMEOUT;

    Journal::instance()->info(periodic
        ? "Tu10Head KLUB: периодическая проверка бдительности - нажмите РБ (К)"
        : "Tu10Head KLUB: однократная проверка бдительности - нажмите РБ (К)");
}

//------------------------------------------------------------------------------
// Экстренное торможение через ЭПК: тормоз держится до нажатия РБ (К).
//------------------------------------------------------------------------------
//------------------------------------------------------------------------------
// Подтверждение бдительности (РБ, кнопка «К»): снять активную проверку и
// свисток КЛУБ-У. На стоянке - отпустить автостоп и служебный тормоз.
// На ходу автостоп держится до полной остановки: машинист должен остановиться
// и нажать РБ ещё раз (иначе экстренное торможение снималось бы на скорости).
//------------------------------------------------------------------------------
void Tu10Head::confirmVigilance()
{
    const bool was_active = klub_check_active || klub_autostop ||
                            klub_auto_brake || klub_whistle;

    klub_check_active = false;
    klub_check_horn   = false;
    klub_check_rest   = 0.0;
    klub_whistle      = false;
    klub_whistle_rest = 0.0;

    if (qAbs(velocity) * 3.6 < 1.0)
    {
        klub_autostop       = false;
        klub_auto_brake     = false;
        klub_brake          = 0.0;
        klub_traction_timer = 0.0;
        if (was_active)
            Journal::instance()->info(QString::fromUtf8(
                "Tu10Head KLUB: РБ - проверка снята, автостоп отпущен (стоянка)"));
    }
    else if (was_active)
    {
        Journal::instance()->info(QString::fromUtf8(
            "Tu10Head KLUB: РБ принят - остановитесь, затем нажмите РБ ещё раз"));
    }
}

//------------------------------------------------------------------------------
void Tu10Head::klubEmergency(const QString &reason)
{
    // Телеметрия рейса: каждый срыв ЭПК (автостоп) - замечание инструктора
    ++trip_epk_trips;

    klub_autostop = true;
    klub_brake = 1.0;
    klub_auto_brake = true;
    klub_check_active = false;
    klub_check_horn = false;
    klub_whistle = false;
    klub_traction_timer = 0.0;

    Journal::instance()->info(
        QString("Tu10Head KLUB: %1 - экстренное торможение (автостоп)").arg(reason));
}

//------------------------------------------------------------------------------
// Случайный интервал периодических проверок: 30-40 с или 60-90 с.
//------------------------------------------------------------------------------
double Tu10Head::klubRandomInterval(const int band)
{
    if (band == 2) return static_cast<double>(QRandomGenerator::global()->bounded(30, 41));
    if (band == 4) return static_cast<double>(QRandomGenerator::global()->bounded(60, 91));
    return 0.0;
}

//------------------------------------------------------------------------------
//------------------------------------------------------------------------------
// Пошаговый статус «холодного» запуска тепловоза ТУ10.
//
// Технологическая последовательность приёмки ТУ10 (индексы - Tu10StartupStep
// в tu10-head.h, количество - сигнал 230, текущий этап - сигнал 229):
//   0 Включить АБ «Масса»                      (Shift+7)
//   1 Включить АВ «ЭСУД» и «Приборная панель»  (Shift+1, Shift+2)
//   2 Включить тумблер «Управление»            (Shift+3)
//   3 Нажать «Пуск» дизеля                     (S или Shift+4)
//   4 Дождаться ХХ, давления масла и ГР ~8 атм
//   5 Зарядить ТМ краном 395 (H -> II) и отпустить кран 254 ([ -> 0).
//     Обязательно ДО включения ЭПК: иначе автостоп разрядит ещё пустую ТМ.
//   6 Включить КЛУБ-У (O) и ЭПК (F)
//   7 Подтвердить бдительность (РБ)            (C или правый Shift)
//   8 Движение: реверс по ходу (R) и контроллер (W - набор, A - сброс)
//
// Реверсор отдельным этапом не проверяется: при «холодном» запуске он уже
// стоит в «0», а пуск дизеля блокируется при любом другом положении.
//
// Битовая маска выполненных этапов хранится в startup_done (сигнал 228).
//------------------------------------------------------------------------------
void Tu10Head::buildStartupHint(const bool diesel_running, const double diesel_rpm)
{
    static const int STEP_NUM = STARTUP_STEPS_NUM;

    int done = 0;

    // 0: АБ включена
    if (mass_on) done |= 1 << TU10_STEP_POWER;
    // 1: питание приборов (ЭСУД + Приборная панель)
    if (esud_on && prib_panel_on) done |= 1 << TU10_STEP_INSTR;
    // 2: тумблер «Управление»
    if (control_on) done |= 1 << TU10_STEP_CONTROL;
    // 3: дизель запущен (вращается с рабочими оборотами)
    if (diesel_running && diesel_rpm > 500.0) done |= 1 << TU10_STEP_START;
    // 4: ХХ и ГР наполнена компрессором до рабочего давления (~8 атм)
    if (diesel_running && diesel_rpm > 500.0 && main_res_pressure >= 0.70)
        done |= 1 << TU10_STEP_IDLE;
    // 5: ТМ заряжена краном 395 до поездного давления (~5 атм) и
    // локомотивный тормоз отпущен (кран 254 в 0). Пока этот этап не
    // выполнен, ЭПК включать нельзя - автостоп разрядит пустую магистраль.
    if (diesel_running && epkLineCharged())
        done |= 1 << TU10_STEP_BRAKES;
    // 6: КЛУБ-У и ЭПК включены (только после зарядки ТМ)
    if (klub_powered && epk_on) done |= 1 << TU10_STEP_KLUB_EPK;
    // 7: бдительность подтверждена (РБ)
    if (epk_armed) done |= 1 << TU10_STEP_VIGILANCE;
    // 8: КЛУБ-У настроен - характеристики введены через «Л» и подтверждены
    // «ВК» с 0 осей, 0 вагонов и массой состава 0 т (следование резервом)
    if (klubSetupDone()) done |= 1 << TU10_STEP_KLUB_SETUP;
    // 9: реверсор по ходу и контроллер в тяге
    if (direction != 0 && km_thrust_pos > 0) done |= 1 << TU10_STEP_MOTION;

    // Маска этапов накапливается: пройденные этапы не гаснут при возврате
    // реверсора в нейтраль или сбросе контроллера (как и требует чек-лист).
    startup_done |= done;

    // Текущий этап - первый невыполненный в накопленной маске
    int step = 0;
    while ((step < STEP_NUM) && (startup_done & (1 << step)))
    {
        ++step;
    }
    if (step >= STEP_NUM) step = STEP_NUM - 1;

    if (step != startup_step)
    {
        startup_step = step;
        static const char *STEP_NAMES[STARTUP_STEPS_NUM] =
        {
            "1. Включите АБ «Масса» (Shift+7)",
            "2. Включите АВ «ЭСУД» и «Приборная панель» (Shift+1, Shift+2)",
            "3. Включите тумблер «Управление» (Shift+3)",
            "4. Нажмите «Пуск» дизеля (S или Shift+4)",
            "5. Дождитесь ХХ, давления масла и ГР ~8 атм",
            "6. Зарядите ТМ краном 395 (T) и отпустите кран 254 ([)",
            "7. Включите КЛУБ-У (O) и ЭПК (F)",
            "8. Подтвердите бдительность - РБ (C)",
            "9. Настройте КЛУБ-У: L -> № маш., № поезда, 0 ос., 0 ваг., 0 т -> Enter (▼ Page Down, ▲ Page Up, >0< Delete)",
            "10. Движение: реверсор W (вперёд) / S (назад), контроллер - набор (A), сброс (D)"
        };

        Journal::instance()->info(QString::fromUtf8("Tu10Head ЗАПУСК: этап %1/%2 - %3")
            .arg(step + 1)
            .arg(STEP_NUM)
            .arg(QString::fromUtf8(STEP_NAMES[qBound(0, step, STARTUP_STEPS_NUM - 1)])));
    }
}

//------------------------------------------------------------------------------
// Тормозная магистраль заряжена краном 395 до поездного давления (~5 атм),
// а локомотивный тормоз отпущен краном 254. Только после этого допускается
// включать ЭПК: на пустой магистрали автостоп её мгновенно разряжает.
//------------------------------------------------------------------------------
// Координата и цель для дисплея БИЛ-УТ.
//
// Координата берётся из параметров движения локомотива (railway_coord профиля
// пути в точке старта) и интегрируется по пройденному пути: значение меняется
// плавно, как на реальном БИЛ-УТ. Если профиль от движка недоступен, отсчёт
// ведётся от нуля - дисплей всё равно «живой».
//------------------------------------------------------------------------------
void Tu10Head::loadKlubRouteInfo()
{
    klub_cfg_ready = false;

    // Рация ДСП: каталог deploy\ai создаётся сразу, чтобы Python-сервис и
    // HUD работали с первого кадра. Ошибка не критична - рация просто
    // останется неактивной (сигнал 236 = 0).
    {
        const QString ai_dir = radioAiDir();
        radio_init = QFileInfo(ai_dir).isDir() || QDir().mkpath(ai_dir);
        if (radio_init)
        {
            Journal::instance()->info(QString::fromUtf8(
                "Tu10Head РАЦИЯ: обмен с сервисом ДСП через %1").arg(ai_dir));
        }
        else
        {
            Journal::instance()->error(QString::fromUtf8(
                "Tu10Head РАЦИЯ: не удалось создать каталог %1").arg(ai_dir));
        }
    }

    // Железнодорожный пикетаж места установки: профиль приходит с движка
    // (getProfilePoint заполняется к моменту инициализации устройств).
    if (profile_point_data.railway_coord != 0.0)
    {
        klub_cfg_coord = profile_point_data.railway_coord;
        klub_cfg_ready = true;
    }

    Journal::instance()->info(QString::fromUtf8(
        "Tu10Head KLUB: дисплей - станция %1, координата %2 м")
        .arg(klub_station)
        .arg(klub_cfg_coord, 0, 'f', 1));
}

//------------------------------------------------------------------------------
// Параметры рейса из deploy\ai\trip_session.json: номер поезда, станции,
// целевая дистанция до пути прибытия и граница участка подхода 20 км/ч.
//------------------------------------------------------------------------------
void Tu10Head::loadTripSession()
{
    QFile session(radioAiDir() + QDir::separator() + "trip_session.json");
    if (!session.open(QIODevice::ReadOnly))
        return;
    const QJsonDocument doc = QJsonDocument::fromJson(session.readAll());
    session.close();
    if (!doc.isObject())
        return;
    const QJsonObject root = doc.object();

    trip_scenario = root.value("scenario_title").toString();
    if (trip_scenario.isEmpty())
        trip_scenario = root.value("scenario").toString();
    trip_loco_id = root.value("loco_id").toString();
    if (root.contains("train_number") && !root.value("train_number").toString().isEmpty())
        trip_train_number = root.value("train_number").toString();
    if (root.contains("departure_station"))
        trip_departure_station = root.value("departure_station").toString();
    if (root.contains("arrival_station"))
        trip_arrival_station = root.value("arrival_station").toString();

    const double target = root.value("target_distance_m").toDouble(trip_target_distance_m);
    if (target > 10.0)
        trip_target_distance_m = target;

    const double approach = root.value("approach_distance_m").toDouble(trip_approach_distance_m);
    if (approach > 0.0)
        trip_approach_distance_m = approach;

    const double approach_v = root.value("approach_speed_kmh").toDouble(trip_approach_speed_kmh);
    if (approach_v > 0.0)
        trip_approach_speed_kmh = approach_v;

    Journal::instance()->info(QString::fromUtf8(
        "Tu10Head РЕЙС: сессия %1, поезд %2, %3 -> %4, цель %5 м, подход %6 м / %7 км/ч")
        .arg(trip_scenario)
        .arg(trip_train_number)
        .arg(trip_departure_station)
        .arg(trip_arrival_station)
        .arg(trip_target_distance_m, 0, 'f', 1)
        .arg(trip_approach_distance_m, 0, 'f', 0)
        .arg(trip_approach_speed_kmh, 0, 'f', 0));
}

//------------------------------------------------------------------------------
double Tu10Head::klubRailwayCoord() const
{
    double coord = klub_cfg_ready ? klub_cfg_coord : 0.0;
    coord += getTrainCoord();
    coord += klub_coord_offset;
    return coord;
}

//------------------------------------------------------------------------------
// Расстояние до цели по ходу движения: основное - до ближайшего светофора
// по АЛС (уменьшается при движении), иначе - до следующего ограничения по
// карте пути. Если данных нет - последнее известное значение (не растёт).
//------------------------------------------------------------------------------
double Tu10Head::klubTargetDistance() const
{
    double dist = 0.0;
    if (alsn_coil) dist = alsn_coil->getNextSignalDistance();
    if (dist <= 0.0 && speedmap) dist = speedmap->getNextLimitDistance();
    if (dist > 0.0) return dist;
    return klub_target_m;
}

//------------------------------------------------------------------------------
// Рация ДСП: каталог обмена. Python-сервис deploy\ai\radio_dsp.py читает
// radio_state.json и пишет radio_response.json, поэтому пути должны совпадать.
//------------------------------------------------------------------------------
QString Tu10Head::radioAiDir() const
{
#ifdef Q_OS_WIN
    // Модуль лежит в <deploy>\modules\tu10\tu10-head.dll (или рядом, при
    // другой раскладке). Ищем вверх по каталогам первый, где есть папка ai
    // рядом с modules: это и есть deploy независимо от рабочего каталога
    // процесса, от которого и рвалась связь с сервисом ДСП.
    static const auto radioAiDirAnchor = [](int v) { return v + 1; };
    void *module = nullptr;
    if (GetModuleHandleExA(0x4 | 0x2,
                           reinterpret_cast<const char *>(&radioAiDirAnchor),
                           &module) != 0 && module != nullptr)
    {
        char path[1024] = { 0 };
        if (GetModuleFileNameA(module, path, sizeof(path)) > 0)
        {
            // Модуль лежит в <lib>\tu10\tu10-head.dll, где <lib> - каталог
            // с модулями (deploy\modules). Каталог обмена - <lib>\..\ai.
            QDir dir(QFileInfo(QString::fromLocal8Bit(path)).absolutePath());
            for (int level = 0; level < 4; ++level)
            {
                const QString ai = dir.absoluteFilePath(QStringLiteral("../ai"));
                if (QFileInfo(ai + QStringLiteral("/radio_dsp.py")).exists() ||
                    QFileInfo(ai + QStringLiteral("/models")).isDir())
                {
                    const QString canonical = QDir::cleanPath(ai);
                    if (QFileInfo(canonical).isDir() || QDir().mkpath(canonical))
                    {
                        return canonical;
                    }
                }
                if (!dir.cdUp())
                {
                    break;
                }
            }
        }
    }
#endif

    // Запасной путь: прежнее поведение через FileSystem
    FileSystem &fs = FileSystem::getInstance();
    return QString::fromStdString(fs.getRouteRootDir()) +
           QDir::separator() + "ai";
}

//------------------------------------------------------------------------------
int Tu10Head::radioStateCode(const QString &state)
{
    const QString s = state.trimmed().toUpper();
    if (s == "RECORDING")  return 1;
    if (s == "PROCESSING") return 2;
    if (s == "SPEAKING")   return 3;
    return 0;   // IDLE
}

//------------------------------------------------------------------------------
// Атомарная запись JSON: пишем во временный файл и заменяем целевой, чтобы
// Python-сервис никогда не прочитал недописанный файл. Windows не даёт
// заменить файл, открытый читателем (сервис читает его 20 раз в секунду),
// поэтому несколько повторов, затем запасной путь - запись поверх целевого.
//------------------------------------------------------------------------------
static bool writeJsonAtomic(const QString &path, const QJsonObject &obj, bool pretty)
{
    const QByteArray data = QJsonDocument(obj).toJson(pretty ? QJsonDocument::Indented
                                                             : QJsonDocument::Compact);

    QFile f(path + ".tmp");
    if (f.open(QIODevice::WriteOnly | QIODevice::Truncate))
    {
        f.write(data);
        f.flush();
        f.close();
    }

    for (int attempt = 0; attempt < 4; ++attempt)
    {
        QFile::remove(path);
        if (QFile::rename(path + ".tmp", path))
        {
            return true;
        }
        QThread::msleep(2);
    }

    // Запасной путь: сервис не успел закрыть файл чтения - пишем поверх
    QFile direct(path);
    if (direct.open(QIODevice::WriteOnly | QIODevice::Truncate))
    {
        direct.write(data);
        direct.flush();
        direct.close();
        QFile::remove(path + ".tmp");
        return true;
    }

    QFile::remove(path + ".tmp");
    return false;
}

//------------------------------------------------------------------------------
// Состояние локомотива для ДСП и флаг передачи с тангенты Q/E.
// Тангента: пока Q или E удерживается - ptt = true; по отпусканию растёт
// releases.ptt_release_seq, и сервис распознаёт ровно эту запись.
//------------------------------------------------------------------------------
void Tu10Head::writeRadioState()
{
    const bool diesel_running = diesel && diesel->isRunning();
    const double diesel_rpm = diesel ? diesel->getRPM() : 0.0;
    const bool brakes_charged = epkLineCharged();
    const bool klub_setup = klubSetupDone();
    const bool checklist_done = (startup_done & ((1 << STARTUP_STEPS_NUM) - 1)) ==
                                ((1 << STARTUP_STEPS_NUM) - 1);

    QJsonObject train;
    // Контекст рейса от лаунчера: сценарий, локомотив, поезд и станции
    // (deploy\ai\trip_session.json, прочитан в loadTripSession()).
    train["trip_scenario"]    = trip_scenario;
    train["trip_loco_id"]     = trip_loco_id;
    train["train_number"]     = trip_train_number;
    train["departure_station"] = trip_departure_station;
    train["arrival_station"]  = trip_arrival_station;
    train["target_distance_m"] = trip_target_distance_m;
    train["approach_distance_m"] = trip_approach_distance_m;
    train["approach_speed_kmh"] = trip_approach_speed_kmh;
    train["diesel_running"]   = diesel_running;
    train["diesel_rpm"]       = static_cast<int>(diesel_rpm);
    train["brakes_charged"]   = brakes_charged;
    train["brake_line_mpa"]   = brake_line_pressure;
    train["kran254_pos"]      = kran_loco;
    train["klub_powered"]     = klub_powered;
    train["klub_setup"]       = klub_setup;
    train["epk_on"]           = epk_on;
    train["epk_armed"]        = epk_armed;
    train["checklist_done"]   = checklist_done;
    train["checklist_done_mask"] = startup_done;
    train["checklist_step"]   = startup_step;
    train["speed_kmh"]        = qAbs(getVelocity()) * 3.6;
    // Прогресс рейса для живых реплик ИИ-инструктора и ДСП
    train["distance_km"]      = trip_distance_m / 1000.0;
    train["speed_limit_kmh"]  = klub_v_dop;
    train["epk_trips_count"]  = trip_epk_trips;
    train["overspeed_count"]  = trip_overspeed_count;
    train["approach_overspeed_count"] = trip_approach_overspeed_count;
    train["trip_completed"]   = trip_completed;
    train["dsp_cleared"]      = trip_dsp_cleared || radio_dsp_cleared;
    train["coordinate_m"]     = klubRailwayCoord();
    train["coordinate_km"]    = klubRailwayCoord() / 1000.0;
    train["station"]          = klub_station;
    train["target"]           = klub_target;
    train["target_distance_m"] = klubTargetDistance();
    train["direction"]        = direction;
    // Контроллер машиниста: -1..+1 (положительное - тяга «Ход», отрицательное -
    // торможение), позиции тяги/торможения и набранная тяга.
    train["throttle"]         = controllerHandlePos();
    train["km_thrust_pos"]    = km_thrust_pos;
    train["km_brake_pos"]     = km_brake_pos;
    train["traction"]         = traction_level;
    train["ed_brake"]         = ed_brake_level;
    train["ready"]            = diesel_running && brakes_charged && klub_setup;

    QJsonObject ptt;
    ptt["pressed"] = radio_ptt_prev;
    const int active_channel = radio_ptt_prev ? radio_ptt_channel_latched : radio_channel;
    ptt["channel"] = active_channel;
    ptt["role"] = active_channel == 2 ? "dsp" : "instructor";

    QJsonObject releases;
    releases["ptt_release_seq"] = radio_ptt_seq;

    QJsonObject root;
    root["type"]      = "magistral-radio-state";
    root["version"]   = 1;
    root["timestamp"] = QDateTime::currentMSecsSinceEpoch();
    root["train"]     = train;
    root["ptt"]       = ptt;
    root["releases"]  = releases;

    const QString statePath = radioAiDir() + QDir::separator() + "radio_state.json";
    const bool written = writeJsonAtomic(statePath, root, true);
    static bool logged_path = false;
    if (!logged_path || !written)
    {
        Journal::instance()->info(QString::fromUtf8("Tu10Head radio IPC: %1 (%2)")
            .arg(statePath, written ? QString::fromUtf8("запись OK") : QString::fromUtf8("ОШИБКА записи")));
        logged_path = written;
    }
}

//------------------------------------------------------------------------------
// Ответ сервиса: статус рации, распознанная фраза машиниста, ответ ДСП и
// флаг разрешения dsp_cleared. Отсутствие файла - не ошибка (сервис может
// ещё загружаться): показываем IDLE.
//------------------------------------------------------------------------------
void Tu10Head::readRadioCmd()
{
    // Актуальный файл ответа сервиса ДСП/инструктора - radio_response.json
    // (его пишет deploy\ai\radio_dsp.py). Старый radio_cmd.json оставлен
    // только как запасной вариант на случай необновлённого сервиса.
    const QString ai_dir = radioAiDir();
    QJsonObject obj;
    bool found = false;
    for (const QString &name : { QStringLiteral("radio_response.json"),
                                 QStringLiteral("radio_cmd.json") })
    {
        QFile f(ai_dir + QDir::separator() + name);
        if (!f.open(QIODevice::ReadOnly))
        {
            continue;
        }
        const QByteArray raw = f.readAll();
        f.close();

        QJsonParseError err{};
        const QJsonDocument doc = QJsonDocument::fromJson(raw, &err);
        if (err.error == QJsonParseError::NoError && doc.isObject())
        {
            obj = doc.object();
            found = true;
            break;
        }
    }
    if (!found)
    {
        return;     // нет/не дописан файл - пропускаем кадр
    }

    // Статус: актуальный radio_response.json даёт service_ready + status_text
    // («ЭФИР: ПРИЁМ / ПЕРЕДАЧА / ОБРАБОТКА», «ГОВОРИТ ДСП / ИНСТРУКТОР»);
    // старый формат - "status" или "radio"."status".
    QString state = obj.value("status").toString();
    if (state.isEmpty() && obj.value("radio").isObject())
    {
        state = obj.value("radio").toObject().value("status").toString();
    }
    if (state.isEmpty())
    {
        const QString status_text = obj.value("status_text").toString();
        if (status_text.contains(QStringLiteral("ПЕРЕДАЧА"), Qt::CaseInsensitive))
            state = QStringLiteral("RECORDING");
        else if (status_text.contains(QStringLiteral("ОБРАБОТКА"), Qt::CaseInsensitive))
            state = QStringLiteral("PROCESSING");
        else if (status_text.contains(QStringLiteral("ГОВОРИТ"), Qt::CaseInsensitive))
            state = QStringLiteral("SPEAKING");
        else if (obj.contains(QStringLiteral("service_ready")))
            state = QStringLiteral("IDLE");
    }
    const int state_code = radioStateCode(state);

    // Роль канала (dsp / instructor) из ответа сервиса.
    const QString role = obj.value("role").toString();

    const bool dsp_cleared = obj.value("dsp_cleared").toBool(radio_dsp_cleared);
    radio_dsp_cleared = dsp_cleared;

    radio_error       = obj.value("error").toBool(false);
    const double raw_level = obj.value("level").toDouble(state_code == 0 ? 0.0 : 1.0);
    radio_level       = qBound(0.0, raw_level, 1.0);

    // Номер ответа: по его смене HUD перечитывает текст и показывает карточку.
    // В radio_response.json отдельного reply_id нет - идентифицируем ответ
    // по паре (текст + флаг разрешения + роль), чтобы не терять смену текста.
    QString dsp = obj.value("display_text").toString();
    if (dsp.isEmpty())
        dsp = obj.value("dsp_text").toString();
    const QString heard = obj.value("recognized").toString();
    static QString last_reply_key;
    const QString reply_key = dsp + QLatin1Char('\x1f') + (dsp_cleared ? QStringLiteral("1") : QStringLiteral("0"))
                              + QLatin1Char('\x1f') + role;
    static bool logged_response_path = false;
    if (!logged_response_path)
    {
        Journal::instance()->info(QString::fromUtf8("Tu10Head radio response IPC: %1")
            .arg(ai_dir + QDir::separator() + QStringLiteral("radio_response.json")));
        logged_response_path = true;
    }
    if (!dsp.isEmpty() && reply_key != last_reply_key)
    {
        last_reply_key = reply_key;
        ++radio_reply_id;
        radio_dsp_text = dsp;

        Journal::instance()->info(QString::fromUtf8(
            "Tu10Head РАЦИЯ: машинист «%1» -> %2 «%3»%4")
            .arg(heard,
                 role == QStringLiteral("instructor") ? QString::fromUtf8("ИНСТРУКТОР")
                                                      : QString::fromUtf8("ДСП"),
                 dsp,
                 dsp_cleared ? QString::fromUtf8(" [разрешение выдано]")
                             : QString()));
    }

    // Вспомогательный счётчик для HUD: 0 IDLE, 1 RECORDING, 2 PROCESSING, 3 SPEAKING
    radio_state_code = state_code;
}

//------------------------------------------------------------------------------
// Сигналы рации ДСП для viewer: индексы 236..241 массива analogSignal
// (enum RadioSignalId). Вызывается из process() каждый кадр и сразу при
// смене тангенты Q/E (stepRadio), чтобы HUD переключался без задержки.
//------------------------------------------------------------------------------
void Tu10Head::pushRadioSignals()
{
    std::vector<float>* as = getAnalogSignals();
    if (!as)
    {
        return;
    }

    if (as->size() < (size_t)FS_RADIO_END) as->resize(FS_RADIO_END, 0.0f);

    const size_t RADIO_BASE = 236;
    (*as)[RADIO_BASE + RS_RADIO_INIT]     = radio_init ? 1.0f : 0.0f;

    // Тангента Q/E в кабине - это сразу «ПЕРЕДАЧА» (1). Иначе - статус
    // сервиса (0 IDLE, 2 PROCESSING, 3 SPEAKING).
    const int state_code = radio_ptt_prev ? 1 : radio_state_code;
    (*as)[RADIO_BASE + RS_RADIO_STATE]    = static_cast<float>(state_code);
    (*as)[RADIO_BASE + RS_RADIO_DSP_OK]   = radio_dsp_cleared ? 1.0f : 0.0f;
    (*as)[RADIO_BASE + RS_RADIO_REPLY_ID] = static_cast<float>(radio_reply_id);
    (*as)[RADIO_BASE + RS_RADIO_ERROR]    = radio_error ? 1.0f : 0.0f;
    // «Эфир»: во время передачи/ответа — 1, в покое — уровень микрофона
    (*as)[RADIO_BASE + RS_RADIO_LEVEL]    =
        static_cast<float>((radio_ptt_prev || radio_state_code != 0)
                           ? 1.0 : radio_level);
}

//------------------------------------------------------------------------------
// Периодический обмен с сервисом ДСП. Файл состояния пишется 10 раз в
// секунду (тангента не должна запаздывать), файл команды читается каждый
// вызов - он небольшой.
//------------------------------------------------------------------------------
void Tu10Head::stepRadio(const double &dt)
{
    if (!radio_init)
    {
        return;
    }

    // Тангента Q (инструктор) / E (ДСП) или мышь (ID 130/131): фронт нажатия -
    // начало новой передачи (сервис начинает запись микрофона), отпускание -
    // рост счётчика releases.ptt_release_seq (сервис запускает распознавание
    // и ответ). Клавиша V больше не используется.
    auto cabValue = [this](const int id) -> bool
    {
        for (const auto &cab : control_inputs)
        {
            if (cab.value(id, 0.0f) > 0.5f) return true;
        }
        return false;
    };
    bool mouse_q = false;
    bool mouse_e = false;
    for (const auto &cab : control_inputs)
    {
        mouse_q = mouse_q || cab.value(130, 0.0f) > 0.5f;
        mouse_e = mouse_e || cab.value(131, 0.0f) > 0.5f;
    }
    constexpr std::uint16_t VK_Q = 0x51;
    constexpr std::uint16_t VK_E = 0x45;
    const bool q_pressed = getKeyState(KEY_Q) || isRawKeyPressed(VK_Q) || mouse_q;
    const bool e_pressed = getKeyState(KEY_E) || isRawKeyPressed(VK_E) || mouse_e;
    const bool ptt = q_pressed || e_pressed;
    static bool radioInputLogged = false;
    if (ptt && !radioInputLogged) {
        radioInputLogged = true;
        Journal::instance()->info(QString::fromUtf8("Tu10Head РАЦИЯ: клавиатурный PTT зарегистрирован, канал %1")
            .arg(e_pressed ? QStringLiteral("E/DSP") : QStringLiteral("Q/инструктор")));
    }
    if (ptt) radio_channel = e_pressed ? 2 : 1;

    if (ptt != radio_ptt_prev)
    {
        if (ptt)
        {
            Journal::instance()->info(QString::fromUtf8("Tu10Head РАЦИЯ: PTT START, канал %1")
                .arg(radio_channel == 2 ? QStringLiteral("DSP/E") : QStringLiteral("INSTRUCTOR/Q")));
        }
        else
        {
            ++radio_ptt_seq;
            Journal::instance()->info(QString::fromUtf8("Tu10Head РАЦИЯ: PTT RELEASE, канал %1")
                .arg(radio_channel == 2 ? QStringLiteral("DSP/E") : QStringLiteral("INSTRUCTOR/Q")));
        }
        radio_ptt_prev = ptt;
        if (ptt) radio_ptt_channel_latched = radio_channel;

        // Статус карточки в HUD меняется в этом же кадре: файл состояния
        // и сигналы 236..241 пишутся сразу, не дожидаясь таймера 10 Гц.
        writeRadioState();
        pushRadioSignals();
        radio_state_timer = 0.1;
    }

    radio_state_timer -= dt;
    if (radio_state_timer <= 0.0)
    {
        radio_state_timer = 0.1;
        writeRadioState();
        pushRadioSignals();
        readRadioCmd();     // ответ сервиса читаем 10 раз/с, а не каждый кадр
    }
}

//------------------------------------------------------------------------------
// directWrite: записать JSON прямо в файл, без "tmp + rename". Нужен windows-
// процессам (viewer.exe), которые держат last_trip.json открытым на чтение,
// и для записи при выгрузке модуля: в деструкторе нельзя делать msleep.
//------------------------------------------------------------------------------
static bool writeJsonDirect(const QString &path, const QJsonObject &obj, bool pretty)
{
    // QSaveFile пишет во временный файл и подменяет целевой rename'ом без
    // длительных ожиданий - безопасно и в деструкторе при выгрузке модуля.
    QSaveFile f(path);
    if (f.open(QIODevice::WriteOnly))
    {
        f.write(QJsonDocument(obj).toJson(pretty ? QJsonDocument::Indented
                                                 : QJsonDocument::Compact));
        return f.commit();
    }
    return false;
}

//------------------------------------------------------------------------------
// Телеметрия рейса: события и метрики курсанта для ИИ-инструктора.
//
// Что отслеживается:
//   * чек-лист «холодного» пуска - все ли 10 этапов пройдены (startup_done);
//   * настройка КЛУБ-У поездными характеристиками (klubSetupDone, «Л» + «ВК»);
//   * разрешение ДСП по рации (dsp_cleared из radio_response.json);
//   * срывы ЭПК / экстренные торможения (счётчик в klubEmergency);
//   * превышения допустимой скорости: число эпизодов и суммарное время;
//   * максимальная скорость и пройденный путь (интеграл |v| dt);
//   * резкие торможения: кран 395 в VI или высокое замедление.
//
// Сессия фиксируется в момент первого события (например, пуск дизеля), а если
// её не было - при записи файла. Чек-лист оценивается по фактической маске
// этапов (она накапливается: этапы «загораются» и не гаснут по ходу запуска).
//------------------------------------------------------------------------------
void Tu10Head::stepTripTelemetry(const double &dt)
{
    if (!radio_init || dt <= 0.0)
    {
        return;
    }

    trip_seconds += dt;

    const double v_ms  = qAbs(velocity);
    const double v_kmh = v_ms * 3.6;

    // --- Пробег и максимальная скорость ---
    trip_distance_m += v_ms * dt;
    if (v_kmh > trip_max_speed_kmh)
    {
        trip_max_speed_kmh = v_kmh;
    }

    // --- Полное выполнение маршрутного задания --------------------------------
    // Целевая дистанция из trip_session.json пройдена и поезд плавно
    // остановился (скорость < 0.5 км/ч). Допуск 5 м — на округление
    // координаты старта/финиша в топологии.
    if (!trip_completed && trip_distance_m >= (trip_target_distance_m - 5.0) && v_kmh < 0.5)
    {
        trip_completed = true;
        Journal::instance()->info(QString::fromUtf8(
            "Tu10Head РЕЙС: маршрутное задание выполнено - пройдено %1 км "
            "(цель %2 км), плавная остановка на станции %3")
            .arg(trip_distance_m / 1000.0, 0, 'f', 2)
            .arg(trip_target_distance_m / 1000.0, 0, 'f', 2)
            .arg(trip_arrival_station));
    }

    // --- Чек-лист «холодного» пуска ---
    const int full_mask = (1 << STARTUP_STEPS_NUM) - 1;
    trip_checklist_mask = startup_done;
    trip_checklist_step = startup_step;
    if ((startup_done & full_mask) == full_mask)
    {
        trip_checklist_done = true;
    }

    // --- КЛУБ-У настроен поездными характеристиками ---
    if (klubSetupDone())
    {
        trip_klub_configured = true;
    }

    // --- Разрешение ДСП по рации ---
    if (!trip_dsp_cleared && (radio_dsp_cleared || readRadioDspCleared()))
    {
        trip_dsp_cleared = true;
        trip_dsp_reply_id = radio_reply_id;
        Journal::instance()->info(QString::fromUtf8(
            "Tu10Head РЕЙС: получено разрешение дежурного по станции"));
    }

    // --- Превышение допустимой скорости ---
    // Считаем только при включённом КЛУБ-У: без него контроль скорости не
    // работает, и допустимая скорость неизвестна.
    const bool overspeed = klub_powered && (v_kmh > klub_v_dop + 1.0);
    if (overspeed)
    {
        if (!trip_overspeed_now)
        {
            trip_overspeed_now = true;
            ++trip_overspeed_count;
            Journal::instance()->info(QString::fromUtf8(
                "Tu10Head РЕЙС: превышение допустимой скорости %1 км/ч (+%2)")
                .arg(v_kmh, 0, 'f', 1)
                .arg(v_kmh - klub_v_dop, 0, 'f', 1));
        }
        trip_overspeed_sec += dt;
        trip_overspeed_max = qMax(trip_overspeed_max, v_kmh - klub_v_dop);
    }
    else
    {
        trip_overspeed_now = false;
    }

    // --- Превышение ограничения 20 км/ч на участке подхода к станции ---
    const double remaining_to_target = trip_target_distance_m - trip_distance_m;
    const bool in_approach_zone = trip_dsp_cleared && !trip_completed &&
                                  remaining_to_target <= trip_approach_distance_m;
    const bool approach_overspeed = in_approach_zone && klub_powered &&
                                    (v_kmh > trip_approach_speed_kmh + 1.0);
    if (approach_overspeed)
    {
        if (!trip_approach_overspeed_now)
        {
            trip_approach_overspeed_now = true;
            ++trip_approach_overspeed_count;
            Journal::instance()->info(QString::fromUtf8(
                "Tu10Head РЕЙС: превышение ограничения подхода %1 км/ч на %2 км/ч (осталось %3 м)")
                .arg(trip_approach_speed_kmh, 0, 'f', 0)
                .arg(v_kmh, 0, 'f', 1)
                .arg(qMax(0.0, remaining_to_target), 0, 'f', 0));
        }
        trip_approach_overspeed_sec += dt;
        trip_approach_overspeed_max = qMax(trip_approach_overspeed_max,
                                           v_kmh - trip_approach_speed_kmh);
    }
    else
    {
        trip_approach_overspeed_now = false;
    }

    // --- Резкие торможения ---
    if (trip_harsh_guard > 0.0)
    {
        trip_harsh_guard = qMax(0.0, trip_harsh_guard - dt);
    }

    // Замедление (не ускорение): изменение модуля скорости в м/с^2
    const double decel = (trip_prev_velocity - v_ms) / dt;
    trip_prev_velocity = v_ms;

    if (trip_harsh_guard <= 0.0 && v_kmh > 1.0 && decel > TRIP_HARSH_DECEL_MS2)
    {
        if (!trip_harsh_decel)
        {
            trip_harsh_decel = true;
            ++trip_harsh_brakes;
            trip_harsh_guard = 4.0;     // одно событие на торможение
            Journal::instance()->info(QString::fromUtf8(
                "Tu10Head РЕЙС: резкое торможение (замедление %1 м/с2)")
                .arg(decel, 0, 'f', 2));
        }
    }
    else if (decel < TRIP_HARSH_DECEL_MS2 * 0.5)
    {
        trip_harsh_decel = false;
    }

    // Кран 395 в VI при движении с высокой скоростью - грубое экстренное
    // торможение (простое перекрытие в VI на малой скорости не считаем).
    // Одно экстренное торможение краном 395 - одно событие, пока кран не
    // вернут из VI (иначе одно торможение считалось каждые 4 с).
    static bool harsh_vi_latched = false;
    if (kran395_pos != 6)
    {
        harsh_vi_latched = false;
    }
    else if (!harsh_vi_latched && trip_harsh_guard <= 0.0 && v_kmh > 10.0 &&
             brake > TRIP_HARSH_BRAKE_FORCE)
    {
        harsh_vi_latched = true;
        ++trip_harsh_brakes;
        trip_harsh_guard = 4.0;
        Journal::instance()->info(QString::fromUtf8(
            "Tu10Head РЕЙС: экстренное торможение краном 395 при %1 км/ч")
            .arg(v_kmh, 0, 'f', 1));
    }

    // --- Фиксация начала сессии ---
    if (!trip_fixed && mass_on)
    {
        trip_fixed = true;
        trip_started_at = QDateTime::currentDateTime().toString(Qt::ISODate);
        Journal::instance()->info(QString::fromUtf8(
            "Tu10Head РЕЙС: сессия начата, телеметрия пишется в last_trip.json"));
        saveTripTelemetry();
        trip_save_timer = 1.0;
        return;
    }

    // --- Периодическая и событийная запись ---
    // Во время движения пишем раз в секунду, в покое - раз в 5 с, а при
    // появлении нового события - сразу.
    trip_save_timer -= dt;
    if (trip_save_timer <= 0.0)
    {
        const bool moving = v_kmh > 0.5;
        saveTripTelemetry();
        trip_save_timer = moving ? 1.0 : 5.0;
    }
}

//------------------------------------------------------------------------------
// Чтение dsp_cleared из radio_response.json «на лету»: файл пишет Python-сервис,
// модуль читает его с частотой шага рации, но ответ мог прийти между
// кадрами. Битый/недописанный файл - просто false.
//------------------------------------------------------------------------------
bool Tu10Head::readRadioDspCleared() const
{
    // Актуальный файл ответа - radio_response.json, старый radio_cmd.json -
    // запасной вариант.
    const QString ai_dir = radioAiDir();
    for (const QString &name : { QStringLiteral("radio_response.json"),
                                 QStringLiteral("radio_cmd.json") })
    {
        QFile f(ai_dir + QDir::separator() + name);
        if (!f.open(QIODevice::ReadOnly))
        {
            continue;
        }
        const QByteArray raw = f.readAll();
        f.close();

        const QJsonDocument doc = QJsonDocument::fromJson(raw);
        if (!doc.isObject())
        {
            continue;
        }
        const QJsonValue v = doc.object().value(QStringLiteral("dsp_cleared"));
        if (v.isBool())
            return v.toBool();
        if (v.isDouble())
            return v.toInt(0) != 0;
        return false;
    }
    return false;
}

//------------------------------------------------------------------------------
// JSON сессии рейса. Формат стабилен: его читают instructor.py (оценка и
// профиль) и последний просмотр в лаунчере.
//------------------------------------------------------------------------------
QJsonObject Tu10Head::tripJson(const bool unloading) const
{
    const bool has_activity = trip_max_speed_kmh > 0.5 || trip_distance_m > 5.0 ||
                              trip_epk_trips > 0 || trip_checklist_done ||
                              trip_klub_configured || trip_dsp_cleared ||
                              (startup_done & ((1 << STARTUP_STEPS_NUM) - 1)) != 0 ||
                              mass_on || klub_powered ||
                              (!trip_started_at.isEmpty() && trip_seconds > 60.0);

    QJsonObject trip;
    trip["trip_id"]            = trip_started_at.isEmpty()
                                     ? QDateTime::currentDateTime().toString(Qt::ISODate)
                                     : trip_started_at;
    trip["started_at"]         = trip["trip_id"];
    trip["saved_at"]           = QDateTime::currentDateTime().toString(Qt::ISODate);
    trip["duration_sec"]       = trip_seconds;
    trip["complete"]           = has_activity;
    trip["unloading"]          = unloading;

    trip["checklist_completed"] = trip_checklist_done;
    trip["checklist_mask"]      = trip_checklist_mask;
    trip["checklist_step"]      = trip_checklist_step;
    trip["klub_configured"]     = trip_klub_configured || klubSetupDone();
    trip["dsp_cleared"]         = trip_dsp_cleared || radio_dsp_cleared;
    trip["dsp_reply_id"]        = trip_dsp_reply_id;

    trip["epk_trips"]           = trip_epk_trips;
    trip["overspeed_count"]     = trip_overspeed_count;
    trip["overspeed_sec"]       = trip_overspeed_sec;
    trip["overspeed_max_kmh"]   = trip_overspeed_max;
    trip["max_speed_kmh"]       = trip_max_speed_kmh;
    trip["distance_m"]          = trip_distance_m;
    trip["distance_km"]         = trip_distance_m / 1000.0;
    trip["target_distance_m"]   = trip_target_distance_m;
    trip["approach_distance_m"] = trip_approach_distance_m;
    trip["approach_speed_kmh"]  = trip_approach_speed_kmh;
    trip["approach_overspeed_count"] = trip_approach_overspeed_count;
    trip["approach_overspeed_sec"]   = trip_approach_overspeed_sec;
    trip["approach_overspeed_max_kmh"] = trip_approach_overspeed_max;
    trip["harsh_brakes"]        = trip_harsh_brakes;
    trip["trip_completed"]      = trip_completed;
    trip["train_number"]        = trip_train_number;
    trip["departure_station"]   = trip_departure_station;
    trip["arrival_station"]     = trip_arrival_station;

    // Контекст рейса для текста разбора
    QJsonObject context;
    context["station"]          = klub_station;
    context["locomotive"]       = QStringLiteral("ТУ10");
    // Сценарий, локомотив, поезд и станции - из сессии лаунчера
    // (trip_session.json, прочитан в loadTripSession()).
    context["scenario"]         = trip_scenario;
    context["scenario_title"]   = trip_scenario;
    context["loco_id"]          = trip_loco_id;
    context["train_number"]     = trip_train_number;
    context["departure_station"] = trip_departure_station;
    context["arrival_station"]  = trip_arrival_station;
    context["target_distance_m"] = trip_target_distance_m;
    context["approach_distance_m"] = trip_approach_distance_m;
    context["approach_speed_kmh"] = trip_approach_speed_kmh;
    context["train_mass_t"]     = klub_param[4];
    context["category"]         = klub_category;
    QJsonArray params;
    for (int i = 0; i < 5; ++i)
    {
        params.append(klub_param[i]);
    }
    context["train_params"]     = params;
    trip["context"]             = context;

    QJsonObject root;
    root["type"]      = QStringLiteral("magistral-last-trip");
    root["version"]   = 1;
    root["timestamp"] = QDateTime::currentMSecsSinceEpoch();
    root["trip"]      = trip;
    return root;
}

//------------------------------------------------------------------------------
// Атомарное сохранение сессии: deploy\ai\last_trip.json. При выгрузке модуля
// (unloading) пишем напрямую - в деструкторе нельзя ждать и копировать tmp-
// файл. Штатная запись идёт в last_trip.json.tmp + rename, чтобы
// instructor.py никогда не прочитал половину файла.
//------------------------------------------------------------------------------
void Tu10Head::saveTripTelemetry(const bool unloading)
{
    if (!radio_init)
    {
        return;
    }

    const QString path = radioAiDir() + QDir::separator() + "last_trip.json";
    const QJsonObject root = tripJson(unloading);

    bool ok = false;
    if (unloading)
    {
        ok = writeJsonDirect(path, root, true);
    }
    else
    {
        ok = writeJsonAtomic(path, root, true);
    }

    // Журнал рейса (только при выгрузке или изменении состояния): в консоль
    // каждый кадр не пишем - процесс симулятора и так нагружен.
    static int last_logged_mask = -1;
    if (unloading || (trip_checklist_mask != last_logged_mask))
    {
        last_logged_mask = trip_checklist_mask;
        Journal::instance()->info(QString::fromUtf8(
            "Tu10Head РЕЙС: %1 (маска %2, км %3, макс %4 км/ч, ЭПК %5, превыш. %6)")
            .arg(ok ? QStringLiteral("телеметрия сохранена")
                    : QStringLiteral("не удалось сохранить last_trip.json"))
            .arg(trip_checklist_mask)
            .arg(trip_distance_m / 1000.0, 0, 'f', 3)
            .arg(trip_max_speed_kmh, 0, 'f', 1)
            .arg(trip_epk_trips)
            .arg(trip_overspeed_count));
    }
}

//------------------------------------------------------------------------------
bool Tu10Head::epkLineCharged() const
{
    return (brake_line_pressure >= 0.45) && (kran_loco == 0);
}

//------------------------------------------------------------------------------
// Причина, по которой пуск дизеля запрещён (пустая строка - можно пускать).
//------------------------------------------------------------------------------
QString Tu10Head::dieselStartBlockReason() const
{
    if (!mass_on || !azv_on[0])
        return QString::fromUtf8("выключена АБ «Масса» (Shift+7)");
    if (!esud_on || !azv_on[1])
        return QString::fromUtf8("отключено АЗВ 2 «Управление ЭСУД»");
    if (!azv_on[2])
        return QString::fromUtf8("отключено АЗВ 3 «Топливный насос»");
    if (!azv_on[3])
        return QString::fromUtf8("отключено АЗВ 4 «Стартер-генератор»");
    if (!prib_panel_on || !azv_on[4])
        return QString::fromUtf8("нет питания приборов: включите АВ «ЭСУД» и «Приборная панель»");
    if (!control_on)
        return QString::fromUtf8("тумблер «Управление» выключен (Shift+3)");
    if (!diag_ready || !azv_on[2] || !azv_on[3])
        return QString::fromUtf8("идёт самотест ЭСУД - подождите");
    if (direction != 0)
        return QString::fromUtf8("реверсор не в нейтрали: переведите рукоятку в «0»");
    return QString();
}

//------------------------------------------------------------------------------
// Питание КЛУБ-У от АБ («Масса»): тумблер «Управление» (control_on),
// тумблер пульта в кабине (control_inputs ID 109) или клавиша O
// (klub_power_manual). Клавиша O может принудительно обесточить пульт
// (klub_power_forced_off) даже при включённом «Управлении» - для сброса
// автостопа. Фронт включения запускает самотест индикации, при выключении
// проверки и автостоп сбрасываются.
//------------------------------------------------------------------------------
void Tu10Head::applyKlubPower()
{
    bool cab109 = false;
    for (const auto &cab : control_inputs)
    {
        if (cab.value(109, 0.0f) > 0.5f) { cab109 = true; break; }
    }

    if (!mass_on) klub_power_forced_off = false;

    klub_powered = mass_on && azv_on[0] && azv_on[6] && !klub_power_forced_off &&
                   (cab109 || control_on || klub_power_manual);

    if (klub_powered && !prev_klub_powered)
    {
        klub_selftest_rest = KLUB_SELFTEST_TIME;
        Journal::instance()->info("Tu10Head KLUB: включение - самотест индикации");
    }
    if (!klub_powered && prev_klub_powered)
    {
        // Выключение КЛУБ-У: сбрасываем автостоп и проверки
        klub_autostop = false;
        klub_auto_brake = false;
        klub_check_active = false;
        klub_check_horn = false;
        klub_whistle = false;
        klub_selftest_rest = 0.0;
        Journal::instance()->info("Tu10Head KLUB: выключение");
    }
    prev_klub_powered = klub_powered;
}

//------------------------------------------------------------------------------
// ЭПК: питание от АБ, контроль взведения и отпуск тормоза по РБ.
// Если ЭПК включён, но бдительность не подтверждена (или питание пропало),
// ЭПК разряжает ТМ (кратковременный автостоп) и требует РБ.
//------------------------------------------------------------------------------
void Tu10Head::stepEpk(double dt)
{
    const bool powered = mass_on;
    const bool was_powered = epk_powered;
    epk_powered = powered;

    if (!powered)
    {
        // Без питания ЭПК отпадает: взвод сбрасывается
        if (was_powered && epk_on)
        {
            Journal::instance()->info(QString::fromUtf8("Tu10Head EPK: питание пропало - ЭПК обесточен"));
        }
        epk_armed = false;
        epk_release_rest = 0.0;
        return;
    }

    if (!epk_on)
    {
        epk_armed = false;
        epk_release_rest = 0.0;
        return;
    }

    // Включение ЭПК: разрядка ТМ (клапан автостопа) на epk_release_rest секунд
    if (epk_release_rest > 0.0)
    {
        epk_release_rest = qMax(0.0, epk_release_rest - dt);
        brake_line_pressure -= 0.06 * dt;
        if (brake_line_pressure < 0.0) brake_line_pressure = 0.0;
    }
}

//------------------------------------------------------------------------------
// Клавиатура и кнопки кабины: пуск/стоп дизеля, тяга, краны, ЭПК, КЛУБ-У.
//------------------------------------------------------------------------------
void Tu10Head::stepKeysControl(double t, double dt)
{
    Q_UNUSED(t)
    if (!diesel) return;

    // --- Самотест ЭСУД по инструкции: пока идёт (2 с), пуск заблокирован ---
    // «Холодный» запуск: сначала АКБ «Масса» (Shift+7), потом АВ «ЭСУД» (Shift+1),
    // АВ «Приборная панель» (Shift+2), тумблер «Управление» (Shift+3) и только
    // затем кнопка «Пуск» (S).
    if (mass_on && azv_on[0] && esud_on && azv_on[1] && prib_panel_on && azv_on[4]) {
        diag_timer += dt;
    } else {
        diag_timer = 0.0;
    }
    if (cab_diag) diag_timer = 0.0;            // повторный самотест
    diag_ready = (diag_timer >= 2.0);

    // --- Пуск / стоп дизеля: клавиши S/T или кнопки на панели №4 ---
    // Стоп дизеля - только Shift+5 (кнопка «Стоп» панели №4).
    // Клавиша T отдана крану машиниста 395 (перевод во II поездное
    // положение, см. обработчик кранов ниже), поэтому останов здесь не
    // читается - иначе T одновременно тормозила бы дизель и ставила кран.

    if (start_pulse > 0.0) start_pulse = qMax(0.0, start_pulse - dt);
    if (stop_pulse  > 0.0) stop_pulse  = qMax(0.0, stop_pulse  - dt);

    // Пуск разрешён только по цепочке: Масса -> ЭСУД -> Приборная панель ->
    // Управление -> конец диагностики. Это и есть «холодный» запуск.
    // Пуск дизеля разрешён только по цепочке (АБ -> ЭСУД -> Приборная панель ->
    // Управление -> конец самотеста ЭСУД) И при реверсорной рукоятке в
    // нейтрали (0): пуск тепловоза с включённым ходом заблокирован.
    const QString block_reason = dieselStartBlockReason();
    const bool can_start = block_reason.isEmpty();
    diesel->setStartCommand(start_pulse > 0.0 && can_start);
    diesel->setStopCommand (stop_pulse  > 0.0);

    if (start_pulse > 0.0 && !can_start) {
        hint_timer += dt;
        if (hint_timer > 0.5) {
            hint_timer = 0.0;
            Journal::instance()->info(QString::fromUtf8("Tu10Head: пуск заблокирован - ") + block_reason);
        }
    } else {
        hint_timer = 0.0;
    }

    // --- Реверсор: W - Вперёд, S - Назад, повторное нажатие - нейтраль (0).
    // W/S читаются по фронту: S удерживается для пуска дизеля, поэтому после
    // пуска клавиша «остывает» (KM_WARMUP_AFTER_START) и не сбрасывает реверс.
    // Переключение хода набранной тяги не даёт: контроллер сбрасывается в 0.
    {
        const bool cur_W = getKeyState(KEY_W);
        const bool cur_S = getKeyState(KEY_S);

        if (cur_W && !prev_km_W && !cur_S)
        {
            const int next = (direction == 1) ? 0 : 1;
            if (next != direction && (km_thrust_pos > 0 || km_brake_pos > 0))
                resetController(QString::fromUtf8("переключён реверсор"));
            direction = next;
            Journal::instance()->info(QString("Tu10Head: reversor (W) -> %1").arg(direction));
        }

        if (cur_S && !prev_km_S && !cur_W && diesel->isRunning() &&
            km_since_edge >= KM_WARMUP_AFTER_START)
        {
            const int next = (direction == -1) ? 0 : -1;
            if (next != direction && (km_thrust_pos > 0 || km_brake_pos > 0))
                resetController(QString::fromUtf8("переключён реверсор"));
            direction = next;
            Journal::instance()->info(QString("Tu10Head: reversor (S) -> %1").arg(direction));
        }

        prev_km_W = cur_W;
        prev_km_S = cur_S;
    }

    // --- Реверсор: R переключает по кругу 0 -> +1 -> -1 -> 0 (дубль W/S) ---
    bool cur_R = getKeyState(KEY_R);
    if (cur_R && !prev_R) {
        if      (direction ==  0) direction =  1;
        else if (direction ==  1) direction = -1;
        else                      direction =  0;
        if (km_thrust_pos > 0 || km_brake_pos > 0) resetController(QString::fromUtf8("переключён реверсор"));
        Journal::instance()->info(QString("Tu10Head: reversor -> %1").arg(direction));
    }
    prev_R = cur_R;

    // --- Краны ---
    // Кран машиниста усл. №395 - 7 фиксированных положений (0-I ... 6-VI).
    // Одно нажатие клавиши переводит рукоятку ровно на 1 позицию, без
    // проскакивания (фронт нажатия + антидребезг). Упирается в I и VI без
    // закольцовки. Позиция I фиксированная.
    //   Вверх (к VI):  Space  (здесь)  и  '  (апостроф - обрабатывает модуль krm395)
    //   Вниз  (к I):   -      (здесь)  и  ;  (точка с запятой - обрабатывает модуль krm395)
    //   Якоря:         T -> II (поездное),  B -> VI (экстренное)
    // H здесь не обрабатывается: клавиша H только показывает/скрывает
    // карточку чек-листа в viewer.
    // Каждая клавиша обрабатывается ровно одним обработчиком, чтобы не было
    // двойного шага: ' и ; ведёт сам модуль BrakeCrane395 (фронт, без автоповтора).
    const bool cur_up = getKeyState(KEY_Space);
    if (cur_up && !prev_kran395_up) {
        if (kran395_pos < 6) setKran395(kran395_pos + 1);   // шаг вверх, упирается в VI
    }
    prev_kran395_up = cur_up;

    const bool cur_down = getKeyState(KEY_Minus);
    if (cur_down && !prev_kran395_down) {
        if (kran395_pos > 0) setKran395(kran395_pos - 1);   // шаг вниз, упирается в I
    }
    prev_kran395_down = cur_down;

    // T управляет только краном 395 (отпуск во II поездное положение).
    // Кран 254 настраивается отдельно, чтобы одна клавиша не двигала два крана.
    const bool cur_T = getKeyState(KEY_T);
    if (cur_T && !prev_T) {
        setKran395(1);      // II поездное
        Journal::instance()->info("Tu10Head: otpusk (kran 395 -> II)");
    }
    prev_T = cur_T;

    const bool cur_B = getKeyState(KEY_B);
    if (cur_B && !prev_B) {
        // Экстренное торможение: тяга сбрасывается в 0, контроллер - в нейтраль
        resetController(QString::fromUtf8("экстренное торможение (кран 395 -> VI)"));
        setKran395(6);      // VI экстренное
        Journal::instance()->info("Tu10Head: ekstrennoe (kran 395 -> VI)");
    }
    prev_B = cur_B;

    // --- Проверка тормозов: продувка ТМ клавишей G ---
    // (щелчок крана 395 и воздух при смене положения - в stepBrakeTest)
    const bool cur_G = getKeyState(KEY_G);
    if (cur_G && !prev_G) {
        produvka_timer = 2.2;
        Journal::instance()->info("Tu10Head: produvka tormoznoi magistrali");
    }
    prev_G = cur_G;

    // Песочница отключена: тангенты рации - клавиши Q/E (см. stepRadio в
    // process()), поэтому здесь остаётся только принудительное выключение.
    sand_on = false;

    // --- КЛУБ-У: подтверждение бдительности клавишей K (дублирует «К») ---
    const bool cur_K = getKeyState(KEY_K);
    if (cur_K && !prev_klub_K)
    {
        onKlubKey(166);
    }
    prev_klub_K = cur_K;

    // --- КЛУБ-У: клавиатурные дубли команд пульта (Л, П, К, Ф, ВК и др.) ---
    stepKlubKeyboard(dt);

    // --- КЛУБ-У: РМП (J), ВК (I), К20 (U) ---
    const bool cur_J = getKeyState(KEY_J);
    if (cur_J && !prev_klub_J) onKlubKey(167);
    prev_klub_J = cur_J;

    const bool cur_I = getKeyState(KEY_I);
    if (cur_I && !prev_klub_I) onKlubKey(164);
    prev_klub_I = cur_I;

    const bool cur_U = getKeyState(KEY_U);
    if (cur_U && !prev_klub_U) onKlubKey(171);
    prev_klub_U = cur_U;

    // Л - поездные характеристики; «▼» - ввод параметра (Page Down):
    // D занята торможением контроллера машиниста.
    const bool cur_L = getKeyState(KEY_L);
    if (cur_L && !prev_klub_L) onKlubKey(163);
    prev_klub_L = cur_L;

    const bool cur_D = getKeyState(KEY_Page_Down);
    if (cur_D && !prev_klub_D) onKlubKey(173);
    prev_klub_D = cur_D;

    // «▲» - предыдущее поле характеристик (Page Up): X занята быстрым
    // сбросом контроллера и отладочным быстрым пуском.
    const bool cur_X = getKeyState(KEY_Page_Up);
    if (cur_X && !prev_klub_X) onKlubKey(174);
    prev_klub_X = cur_X;

    // --- КЛУБ-У: клавиатурное дублирование кнопок панели (БИП-УТ) ---
    // Панель управляется мышью (ID 150..175), но те же действия продублированы
    // на клавиатуре, чтобы КЛУБ-У работал и без мыши. Используется цифровой
    // блок (numpad) и свободные буквы, чтобы не конфликтовать с органами
    // управления тепловозом (тяга, краны, тумблеры).
    // Цифры набора числа: numpad 0..9 -> onKlubKey(150..159).
    {
        static const int KP_DIGIT_KEYS[10] = {
            KEY_KP_0, KEY_KP_1, KEY_KP_2, KEY_KP_3, KEY_KP_4,
            KEY_KP_5, KEY_KP_6, KEY_KP_7, KEY_KP_8, KEY_KP_9
        };
        // Раскладка панели: ID 150..159 = 5 6 7 8 9 0 1 2 3 4 (см. onKlubKey).
        // На numpad клавиша N -> соответствующая цифра -> ID (150 + индекс).
        for (int n = 0; n < 10; ++n)
        {
            const bool cur_kp = getKeyState(KP_DIGIT_KEYS[n]);
            // Статические фронты для каждой цифры numpad
            static bool prev_kp[10] = {false};
            if (cur_kp && !prev_kp[n])
            {
                // numpad N вводит цифру N -> ID 150 + позиция этой цифры на панели
                static const int DIGIT_TO_ID[10] = {
                    155, 156, 157, 158, 159, 150, 151, 152, 153, 154
                };
                onKlubKey(DIGIT_TO_ID[n]);
            }
            prev_kp[n] = cur_kp;
        }
    }

    // +/- на numpad: увеличить/уменьшить набранное число
    {
        static bool prev_kp_add = false, prev_kp_sub = false;
        const bool cur_add = getKeyState(KEY_KP_Add);
        if (cur_add && !prev_kp_add) onKlubKey(160);
        prev_kp_add = cur_add;
        const bool cur_sub = getKeyState(KEY_KP_Subtract);
        if (cur_sub && !prev_kp_sub) onKlubKey(161);
        prev_kp_sub = cur_sub;
    }

    // Прочие кнопки панели на свободных клавишах (одно нажатие = действие):
    //   P - ОТМР / направление (169), Delete - «>0<» обнулить параметр (172),
    //   Z - П ввод номера пути (162); «▼»/«▲» - Page Down/Page Up (173/174),
    //   M - кассета (165) обрабатывается в stepKlubKeyboard (без дубля).
    {
        static bool p_p = false;
        static bool p_c = false, p_z = false;

        auto edge_kp = [this](int key, int klub_id, bool &prev)
        {
            const bool cur = getKeyState(key);
            if (cur && !prev) onKlubKey(klub_id);
            prev = cur;
        };

        edge_kp(KEY_P, 169, p_p);
        // C занята кнопкой РБ (взвод ЭПК).
        edge_kp(KEY_Delete, 172, p_c);
        edge_kp(KEY_Z, 162, p_z);
    }

    // --- КЛУБ-У: одиночная клавиша O (без Shift) - переключатель питания ---
    // Питание КЛУБ-У - только от аккумуляторной батареи (АБ «Масса»).
    // Дублирует тумблер питания пульта в кабине (control_inputs ID 109) и
    // тумблер «Управление»: позволяет включить/выключить КЛУБ-У одной клавишей.
    // ВАЖНО: обрабатывается ДО stepEpk (который вызывается в process() раньше),
    // поэтому питание применяем здесь же: без этого на одном шаге КЛУБ-У
    // остаётся под напряжением, а автостоп не снимается.
    {
        const bool cur_O = getKeyState(KEY_O);
        if ((cur_O && !prev_klub_O) || cab_klub_click_edge)
        {
            if (!mass_on)
            {
                Journal::instance()->info(QString::fromUtf8(
                    "Tu10Head KLUB: нет питания - включите АБ (Shift+7)"));
            }
            else
            {
                // Инвертируем фактическое состояние: если пульт был под
                // питанием (в т.ч. от «Управления»), O обесточивает его
                // принудительно; повторное O снова подаёт питание.
                const bool was_on = klub_powered;
                klub_power_manual = !was_on;
                klub_power_forced_off = was_on;
                // Повторная подача питания перезапускает самотест индикации:
                // O - удобный способ «перезагрузить» пульт после автостопа.
                if (!was_on)
                {
                    klub_selftest_rest = KLUB_SELFTEST_TIME;
                }
                applyKlubPower();
                Journal::instance()->info(QString::fromUtf8("Tu10Head KLUB: питание (клавиша O) -> ")
                    + (!was_on ? QString::fromUtf8("вкл") : QString::fromUtf8("выкл")));
            }
        }
        prev_klub_O = cur_O || cab_klub_click_edge;
    }

    // --- ЭПК: F (без Shift) - тумблер ЭПК, C (без Shift) - РБ ---
    // ЭПК питается только от АБ. После включения ЭПК разряжает ТМ и требует
    // подтверждения бдительности: РБ (C или K) взводит ЭПК и отпускает тормоз.
    {
        const bool cur_F = getKeyState(KEY_F);
        if ((cur_F && !prev_epk_F) || cab_epk_click_edge)
        {
            if (!mass_on)
            {
                Journal::instance()->info(QString::fromUtf8(
                    "Tu10Head EPK: нет питания - включите АБ (Shift+7)"));
            }
            else if (!epk_on && !epkLineCharged())
            {
                // Технологический порядок приёмки: ЭПК включается только
                // после зарядки ТМ краном 395 и отпуска крана 254, иначе
                // автостоп разрядит ещё пустую магистраль.
                Journal::instance()->info(QString::fromUtf8(
                    "Tu10Head EPK: ТМ не заряжена - сначала кран 395 в II (T), "
                    "кран 254 в 0 ([), затем включите ЭПК (F)"));
            }
            else
            {
                epk_on = !epk_on;
                epk_armed = false;
                epk_release_rest = epk_on ? 2.0 : 0.0;
                Journal::instance()->info(QString::fromUtf8("Tu10Head EPK: ЭПК -> ")
                    + (epk_on ? QString::fromUtf8("вкл") : QString::fromUtf8("выкл")));
            }
        }
        prev_epk_F = cur_F || cab_epk_click_edge;

        // РБ: C (без Shift) или правый Shift (KEY_Shift_R) - см. ниже.
        const bool cur_C = getKeyState(KEY_C);
        const bool cur_rshift = getKeyState(KEY_Shift_R);
        if ((cur_C && !prev_epk_C) || (cur_rshift && !prev_epk_rshift) ||
            (cab_rb_button && !prev_rb_btn))
        {
            // РБ подтверждает бдительность и снимает проверку/автостоп КЛУБ-У.
            // ТМ повторно не разряжаем (epk_release_rest = 0): на включении ЭПК
            // её уже стравил клапан автостопа, второго стравливания быть не
            // должно - иначе каждое нажатие РБ снова поднимает brake.
            confirmVigilance();
            if (epk_powered && epk_on)
            {
                epk_armed = true;
                epk_release_rest = 0.0;
                Journal::instance()->info(QString::fromUtf8("Tu10Head EPK: РБ - бдительность подтверждена"));
            }
            else if (klub_powered)
            {
                Journal::instance()->info(QString::fromUtf8("Tu10Head EPK: РБ - проверка КЛУБ-У снята"));
            }
            else
            {
                Journal::instance()->info(QString::fromUtf8(
                    "Tu10Head EPK: РБ - ЭПК обесточен (нужны АБ и ЭПК: Shift+7, F)"));
            }
        }
        prev_epk_C = cur_C;
        prev_epk_rshift = cur_rshift;
        prev_rb_btn = cab_rb_button;
    }

    // --- Отладка: раз в секунду печатаем состояние ---
    dbg_timer += dt;
    if (dbg_timer >= 1.0) {
        dbg_timer = 0.0;
        Journal::instance()->info(QString("Tu10Head: KM=%1 pos=%2 thrust=%3 dir=%4 brake=%5")
            .arg(controllerHandlePos(), 0, 'f', 3)
            .arg(controllerPosName())
            .arg(traction_level, 0, 'f', 2)
            .arg(direction)
            .arg(brake, 0, 'f', 2));
    }

    // --- Целевые обороты дизеля (по инструкции: ХХ 600, номинал 1900) ---
    // Обороты задаёт ступень тяги Х1..Х3 (950 / 1400 / 1900 об/мин), чтобы
    // машинист видел прямой отклик на позицию контроллера. Тяга при этом
    // набирается плавно (traction_level), поэтому набор позиций не даёт
    // рывка на тележках. В нейтрали и в зоне торможения - холостой ход 600.
    const int thrust_step = (tractionPermitted() && km_thrust_pos > 0)
            ? qBound(0, km_thrust_pos, KM_THRUST_STEPS)
            : 0;
    diesel->setTargetRPM(KM_STEP_RPM[thrust_step]);
}

//------------------------------------------------------------------------------
// Контроллер машиниста: шаг позиций по клавишам (шкала 3+3+0).
//   A - вперёд (в сторону тяги): из нейтрали в Х1, далее Х2, Х3;
//       из зоны торможения Т3..Т1 по одной ступени обратно к 0;
//   D - назад (в сторону торможения): из тяги Х3..Х1 по одной позиции
//       к 0, из нейтрали в зону торможения Т1..Т3;
//   X или двойное нажатие A/D - быстрый сброс в нейтраль (0).
// Одно нажатие = ровно одна позиция: автоповтора при удержании клавиши нет
// (раньше при обычном нажатии позиция проскакивала).
//------------------------------------------------------------------------------
void Tu10Head::stepControllerKeys(const double &dt)
{
    const bool cur_A = getKeyState(KEY_A);
    const bool cur_D = getKeyState(KEY_D);
    const bool cur_X = getKeyState(KEY_X);

    km_since_edge += dt;

    // Шаг к тяге (A) или к торможению (D). Знак: +1 - вперёд, -1 - назад.
    auto stepTo = [this](int sign)
    {
        if (sign > 0)
        {
            // Вперёд: сначала гасим торможение Т3..Т1, затем набираем тягу.
            if (km_brake_pos > 0)        --km_brake_pos;
            else if (km_thrust_pos < KM_THRUST_STEPS) ++km_thrust_pos;
        }
        else
        {
            // Назад: сначала сбрасываем тягу Х3..Х1, затем входим в Т1..Т3.
            if (km_thrust_pos > 0)       --km_thrust_pos;
            else if (km_brake_pos < KM_BRAKE_STEPS) ++km_brake_pos;
        }
        Journal::instance()->info(QString::fromUtf8("Tu10Head КМ -> %1").arg(controllerPosName()));
    };

    // Быстрый сброс клавишей X (в исходном состоянии - тоже сброс).
    if (cur_X && !prev_km_X)
    {
        if (km_thrust_pos > 0 || km_brake_pos > 0)
            resetController(QString::fromUtf8("быстрый сброс (X)"));
    }
    prev_km_X = cur_X;

    // Фронты A/D: одно нажатие - одна позиция, двойное - сброс в нейтраль.
    if (cur_A && !prev_km_A)
    {
        if (km_since_edge <= KM_DOUBLE_CLICK && (km_thrust_pos > 0 || km_brake_pos > 0))
            resetController(QString::fromUtf8("двойное нажатие A"));
        else
            stepTo(+1);
        km_since_edge = 0.0;
    }
    if (cur_D && !prev_km_D)
    {
        if (km_since_edge <= KM_DOUBLE_CLICK && (km_thrust_pos > 0 || km_brake_pos > 0))
            resetController(QString::fromUtf8("двойное нажатие D"));
        else
            stepTo(-1);
        km_since_edge = 0.0;
    }

    prev_km_A = cur_A;
    prev_km_D = cur_D;
}

//------------------------------------------------------------------------------
// Плавная работа контроллера: рукоятка перекладывается между позициями,
// тяга набирается и сбрасывается с ограничением темпа (без рывков на
// тележках), гидродинамический тормоз вводится и выводится плавно.
//------------------------------------------------------------------------------
void Tu10Head::stepController(const double &dt)
{
    if (!diesel) return;

    // Целевая координата рукоятки: +уровень ступени тяги (Х1..Х3)
    // или -уровень ступени торможения (Т1..Т3): ±0.35, ±0.70, ±1.00.
    const double target = (km_thrust_pos > 0)
            ? KM_STEP_LEVEL[qBound(0, km_thrust_pos, KM_THRUST_STEPS)]
            : -KM_STEP_LEVEL[qBound(0, km_brake_pos, KM_BRAKE_STEPS)];

    // Перекладка рукоятки: не быстрее km_move_rate позиций в секунду
    // (вторая-третья ступени упираются в свой фиксированный угол).
    const double move = km_move_rate * dt / static_cast<double>(KM_THRUST_STEPS);
    if (thrust < target)      thrust = qMin(target, thrust + move);
    else if (thrust > target) thrust = qMax(target, thrust - move);

    // Ступень торможения для индикации и анимации: доля Т1..Т3.
    const double ed_target = KM_STEP_LEVEL[qBound(0, km_brake_pos, KM_BRAKE_STEPS)];

    // Защита от «дурака»: тяга разрешена только при работающем дизеле,
    // включённом «Управлении», реверсоре по ходу, отпущенных тормозах и
    // без срыва ЭПК. Если запрет возник во время движения - набранная тяга
    // плавно сбрасывается в 0, а рукоятка КМ автоматически возвращается в
    // нейтраль (положение 0), как при срабатывании защиты.
    const bool permitted = tractionPermitted();
    if (!permitted && km_thrust_pos > 0)
    {
        const QString reason = km_block_reason.isEmpty()
                ? QString::fromUtf8("заблокирована тяга")
                : km_block_reason;
        Journal::instance()->info(QString::fromUtf8("Tu10Head КМ: тяга сброшена - ") + reason);
        km_thrust_pos = 0;
        km_since_edge = 99.0;
    }

    const double demand = (permitted && km_thrust_pos > 0)
            ? KM_STEP_LEVEL[qBound(0, km_thrust_pos, KM_THRUST_STEPS)]
            : 0.0;
    if (traction_level < demand)
        traction_level = qMin(demand, traction_level + traction_rate * dt);
    else
        traction_level = qMax(demand, traction_level - traction_rate * 1.4 * dt);

    // Гидродинамический тормоз: ввод и вывод плавно, ниже 10 км/ч торможение
    // контроллером неэффективно (замедление даёт пневматика).
    const double v_abs = qAbs(velocity);
    const double ed_demand = (v_abs > ed_brake_min_speed) ? ed_target : 0.0;
    if (ed_brake_level < ed_demand)
        ed_brake_level = qMin(ed_demand, ed_brake_level + ed_brake_rate * dt);
    else
        ed_brake_level = qMax(ed_demand, ed_brake_level - ed_brake_rate * 1.5 * dt);
}

//------------------------------------------------------------------------------
// Сброс контроллера в нейтраль: позиции обнуляются, тяга и торможение
// выводятся плавно (показывается в журнале причина сброса).
//------------------------------------------------------------------------------
void Tu10Head::resetController(const QString &reason)
{
    const bool had_thrust = (km_thrust_pos > 0) || (traction_level > 0.01);
    const bool had_brake  = (km_brake_pos > 0)  || (ed_brake_level > 0.01);

    km_thrust_pos = 0;
    km_brake_pos  = 0;
    km_settle_rest = 0.0;

    if (had_thrust || had_brake)
    {
        Journal::instance()->info(QString::fromUtf8("Tu10Head КМ -> 0 (") + reason + QString(")"));
    }
}

//------------------------------------------------------------------------------
// Разрешена ли тяга. Блокировки безопасности:
//   - дизель не работает (или не запущен);
//   - выключен тумблер «Управление»;
//   - реверсор в нейтрали (0) или включён пневматический тормоз;
//   - срыв ЭПК / автостоп КЛУБ-У (экстренное торможение).
// Причина запоминается в km_block_reason (для журнала и HUD).
//------------------------------------------------------------------------------
bool Tu10Head::tractionPermitted() const
{
    Tu10Head *self = const_cast<Tu10Head *>(this);

    if (!diesel || !diesel->isRunning())
        self->km_block_reason = QString::fromUtf8("дизель не запущен");
    else if (!control_on)
        self->km_block_reason = QString::fromUtf8("выключен тумблер «Управление»");
    else if (direction == 0)
        self->km_block_reason = QString::fromUtf8("реверсор в нейтрали (0)");
    else if (klub_autostop || klub_auto_brake || kran395_pos == 6)
        self->km_block_reason = QString::fromUtf8("срыв ЭПК / экстренное торможение");
    else if (epk_on && !epk_armed)
        self->km_block_reason = QString::fromUtf8("ЭПК не взведён - подтвердите бдительность РБ (C)");
    else if (!azv_on[15])
        self->km_block_reason = QString::fromUtf8("отключены цепи тяги (АЗВ 16)");
    else if (brake > 0.05)
        self->km_block_reason = QString::fromUtf8("включён пневматический тормоз");
    else
    {
        self->km_block_reason.clear();
        return true;
    }
    return false;
}

//------------------------------------------------------------------------------
// Положение рукоятки контроллера для анимации (сигнал FS_THROTTLE).
// Ровно 0 в нейтрали - рукоятка стоит строго вертикально; три фиксированных
// угла вперёд в зоне тяги «ХОД» (+0.33, +0.66, +1.0) и три назад в зоне
// торможения «ТОРМОЗ» (-0.33, -0.66, -1.0). Если рукоятка уже стоит в
// конечном положении ступени, возвращаем точное значение ступени, чтобы
// анимация не «дрожала» у конечного угла.
//------------------------------------------------------------------------------
double Tu10Head::controllerHandlePos() const
{
    double pos = thrust;
    if (km_thrust_pos > 0)        pos =  KM_STEP_LEVEL[qBound(0, km_thrust_pos, KM_THRUST_STEPS)];
    else if (km_brake_pos > 0)    pos = -KM_STEP_LEVEL[qBound(0, km_brake_pos, KM_BRAKE_STEPS)];
    if (qAbs(pos) < 0.004) pos = 0.0;
    return qBound(-1.0, pos, 1.0);
}

//------------------------------------------------------------------------------
// Название позиции контроллера для журнала и подсказок.
//------------------------------------------------------------------------------
QString Tu10Head::controllerPosName() const
{
    if (km_thrust_pos > 0)
        return QString::fromUtf8("Ход %1").arg(km_thrust_pos);
    if (km_brake_pos > 0)
        return QString::fromUtf8("Тормоз %1").arg(km_brake_pos);
    return QString::fromUtf8("0 (нейтраль)");
}

//------------------------------------------------------------------------------
// Отладочный быстрый пуск (клавиша X) обрабатывается в stepCabControls:
// поднимает дизель и давление без ручной цепочки, если разрешён в конфиге.
//------------------------------------------------------------------------------
void Tu10Head::stepQuickStart(double dt)
{
    Q_UNUSED(dt)
}

//------------------------------------------------------------------------------
void Tu10Head::applyTraction(const double &dt)
{
    Q_UNUSED(dt)
    if (!diesel) return;

    // --- 1. Тяга дизель-гидравлической передачи ---
    // Усилие пропорционально плавно набранной тяге (позиции контроллера),
    // ограничено сцеплением и мощностью дизеля. Направление - по реверсору.
    double F_traction = 0.0;
    if (traction_level > 0.0 && tractionPermitted())
    {
        // Крутящий момент дизеля на текущих оборотах -> момент на колёсах.
        double M_wheel = diesel->getTorque() * gear_ratio * gear_efficiency * traction_level;
        double R_wheel = rk.empty() ? 0.3 : rk[0];
        double F_wheel = M_wheel / R_wheel;

        // Ограничение по мощности дизеля (230 л.с. = 169 кВт): F <= P / v
        const double v = qMax(qAbs(velocity), 0.8);
        const double F_power = 169000.0 / v;
        if (F_wheel > F_power) F_wheel = F_power;

        // Ограничение по сцеплению: 62,7 кН при трогании (мю = 0,33)
        if (F_wheel > max_traction_force) F_wheel = max_traction_force;

        F_traction = direction * F_wheel;

        // Конструкционная скорость по инструкции - 50 км/ч (13,9 м/с)
        if (direction > 0 && velocity >=  13.9) F_traction = 0.0;
        if (direction < 0 && velocity <= -13.9) F_traction = 0.0;
    }

    // --- 2. Гидродинамический тормоз (зона «ТОРМОЗ») ---
    // Усилие пропорционально ступени Т1..Т3, действует против движения и
    // слабеет с падением скорости; ниже 10 км/ч неэффективен.
    double F_ed_brake = 0.0;
    if (ed_brake_level > 0.0 && qAbs(velocity) > 0.01)
    {
        const double v_abs = qAbs(velocity);
        double k = (v_abs - ed_brake_min_speed) / (ed_brake_min_speed * 2.0);
        k = qBound(0.0, k, 1.0);
        F_ed_brake = -((velocity > 0.0) ? 1.0 : -1.0)
                     * ed_brake_force_max * ed_brake_level * k;
    }

    // --- 3. Пневматический тормоз (краны 395/254, КЛУБ-У) ---
    double F_brake = 0.0;
    if (brake > 0.0 && qAbs(velocity) > 0.01) {
        F_brake = -((velocity > 0.0) ? 1.0 : -1.0) * brake * brake_force_max;
    }

    setActiveCommonForce(0, F_traction + F_ed_brake + F_brake);
}

//------------------------------------------------------------------------------
double Tu10Head::mainResist(const double &velocity)
{
    return Vehicle::mainResist(velocity);
}

//------------------------------------------------------------------------------
double Tu10Head::wheelrailFriction(const double &velocity)
{
    return Vehicle::wheelrailFriction(velocity);
}

//------------------------------------------------------------------------------
GET_MODULE(Tu10Head)

//------------------------------------------------------------------------------
// Заполняет аналоговые сигналы, которые читает дисплей КЛУБ-У
// (modules/ep1m/club-u-display.dll). Индексы и смысл восстановлены
// дизассемблированием ClubUDisplay::update():
//
//   146..153 - имя станции (8 символов, коды Unicode)
//   154..177 - имя цели/маршрута (24 символа)
//   178      - время по расписанию, с от полуночи
//   179      - координата по маршруту, км (DLL печатает '%0.3f')
//   180      - запрет отпуска тормозов
//   181      - активная кабина: 1.0 для дисплея с SignalID 144,
//              2.0 для дисплея с SignalID 145
//   182      - сигнал БИЛ: 1=К, 2=КЖ, 3=Ж, 4=З, 0=Б
//   183      - число зелёных ячеек в показании (0 при «Б»)
//   184      - индикатор "прямо", 185 - "бок"
//   186      - проверка бдительности / свисток / автостоп
//               187 - "М", 188 - "П", 189 - кассета
//   190      - скорость, км/ч
//   191      - Vдоп, км/ч
//   192      - Vцел, км/ч
//   193      - реверсор: 1 вперёд, -1 назад, 0 нейтраль
//   194      - расстояние до светофора, м
//   195..197 - давление ТМ и УР (кабина 1 / кабина 2), кгс/см2
//   199      - ускорение, м/с2
//   206      - текущее время, с от полуночи
//------------------------------------------------------------------------------
void Tu10Head::fillKlubSignals(std::vector<float> *as, const simulator_time_t &t)
{
    if (!as) return;

    // Дисплей читает сигнал 206, поэтому массив должен быть не короче 207.
    const size_t KLUB_SIGNALS = 224;
    if (as->size() < KLUB_SIGNALS) as->resize(KLUB_SIGNALS, 0.0f);

    // Строки дисплея БИЛ-УТ. Станция - ближайшая по маршруту
    // («ВОЛГОДОНСКАЯ» для первого перегона), цель - литера ближайшего
    // светофора, переданная АЛС («Н» - входной на Н), либо литера по умолчанию.
    QString station = klub_station;
    QString next_liter;
    if (alsn_coil) next_liter = alsn_coil->getNextSignalLiter().trimmed();
    if (next_liter.isEmpty()) next_liter = klub_target;
    QString target = next_liter;

    // Служебная страница «Ф» - сводка введённых характеристик.
    if (klub_func_page == 1)
    {
        station = QString::fromUtf16(u"\u0424\u0410\u041A\u0422");   // ФАКТ
        target = QString::fromUtf8(KLUB_CATEGORIES[klub_category].name);
        target += QString(" N%1").arg(klub_param[1], 5, 10, QLatin1Char('0'));
        target += QString(" M%1").arg(klub_param[4]);
    }
    // Режим «П» - ввод номера пути.
    else if (klub_route_number == -1)
    {
        station = QString::fromUtf16(u"\u041F\u0423\u0422\u042C");    // ПУТЬ
        target = QString::fromUtf16(u"\u041D\u041E\u041C\u0415\u0420 "
                                    u"\u041F\u0423\u0422\u0418");     // НОМЕР ПУТИ
    }
    // Режим «К» - ввод поправки координаты.
    else if (klub_coord_mode != 0)
    {
        station = QString::fromUtf16(u"\u041A\u041E\u041E\u0420\u0414");  // КООРД
        target = (klub_coord_mode == 1)
                ? QString::fromUtf16(u"\u041A\u041C")                       // КМ
                : QString::fromUtf16(u"\u041C\u0415\u0422\u0420\u042B"); // МЕТРЫ
    }
    // Режим «Л» - наименование параметра в информационной строке.
    else if (klub_entry >= 0)
    {
        target = QString::fromUtf8(KLUB_PARAMS[klub_entry].name);
        // На значении «НОМЕР ПОЕЗДА» дополнительно показываем категорию.
        if (klub_entry == 1)
            target = QString::fromUtf8(KLUB_CATEGORIES[klub_category].name)
                   + " " + target;
    }

    for (size_t i = 0; i < 8; ++i)
    {
        (*as)[146 + i] = (i < static_cast<size_t>(station.size()))
                ? static_cast<float>(station.at(static_cast<int>(i)).unicode())
                : 32.0f;
    }
    for (size_t i = 0; i < 24; ++i)
    {
        (*as)[154 + i] = (i < static_cast<size_t>(target.size()))
                ? static_cast<float>(target.at(static_cast<int>(i)).unicode())
                : 32.0f;
    }

    // Время суток (секунды от полуночи). server_time_t хранит время
    // с точностью до 0.1 мс, getSecondsSinceMidnight() не константный.
    server_time_t st = t.time;
    const float sec_of_day = static_cast<float>(st.getSecondsSinceMidnight());
    (*as)[178] = sec_of_day;    // время по расписанию
    (*as)[206] = sec_of_day;    // текущее время

    // Активная кабина: DLL показывает блоки только при ненулевом сигнале
    // с индексом, равным SignalID дисплея (144 — кабина 1).
    (*as)[144] = klub_powered ? 1.0f : 0.0f;
    (*as)[145] = klub_powered ? 1.0f : 0.0f;

    // Координата дисплею нужна в километрах (0…9999.999) с точностью
    // до метра: DLL форматирует её как '%0.3f'. Клавиатурой можно ввести
    // поправку координаты (клавиши «ВК»/«ОС»).
    // Координата дисплея - железнодорожный пикетаж (км.м): пикетаж точки
    // старта из профиля пути + пройденный путь (интеграл скорости) +
    // поправка «К». Значение плавно меняется при движении тепловоза,
    // DLL форматирует как '%0.3f' км (0…9999.999).
    (*as)[179] = static_cast<float>(klubRailwayCoord() / 1000.0);

    (*as)[180] = (klub_zapret || klub_auto_brake) ? 1.0f : 0.0f;  // запрет отпуска
    // 207: 1 - характеристики введены (номер поезда и категория
    // подтверждены «ВК»), 0 - КЛУБ-У не настроен (HUD, сценарий).
    (*as)[207] = klub_train_set ? 1.0f : 0.0f;
    // 208: 1 - настройка для одиночного тепловоза резервом выполнена
    // (подтверждено «ВК»: 0 осей, 0 вагонов, масса состава 0 т).
    (*as)[208] = klubSetupDone() ? 1.0f : 0.0f;
    (*as)[181] = 1.0f;          // номер активной кабины (для 144 — 1.0)

    // Расстояние до ближайшего светофора (АЛС) - см. klubTargetDistance().

    // Сигнал БИЛ: 1=К, 2=КЖ, 3=Ж, 4=З; 0 — «Б» (белый).
    (*as)[182] = static_cast<float>(klub_signal < 4 ? klub_signal + 1 : 0);
    int cells = (klub_signal < 4) ? klub_signal + 1 : 0;
    if (klub_flash_timer > 0.0 || klub_selftest_rest > 0.0) cells = 4;           // проверка ламп/повтор
    (*as)[183] = static_cast<float>(cells);          // число свободных блок-участков

    (*as)[184] = klub_side ? 0.0f : 1.0f;  // прямо
    (*as)[185] = klub_side ? 1.0f : 0.0f;  // бок
    (*as)[186] = (klub_check_active || klub_whistle || klub_autostop) ? 1.0f : 0.0f;  // проверка бдительности
    (*as)[187] = klub_ind_m ? 1.0f : 0.0f;      // "М"
    (*as)[188] = klub_ind_p ? 1.0f : 0.0f;      // "П"
    (*as)[189] = klub_cassette ? 1.0f : 0.0f;   // кассета

    const double v_kmh = qAbs(velocity) * 3.6;
    (*as)[190] = static_cast<float>(v_kmh);

    (*as)[191] = static_cast<float>(klub_v_dop);
    (*as)[192] = static_cast<float>(klub_v_tsel);

    (*as)[193] = static_cast<float>(direction);

    // Расстояние до цели, м: до ближайшего светофора по АЛС (уменьшается при
    // движении), иначе - до следующего ограничения по карте пути; без данных -
    // последнее известное значение. В режимах ввода на этом месте набираемое
    // значение.
    double dist_to_target = klubTargetDistance();
    if (klub_coord_mode != 0)
        (*as)[194] = static_cast<float>(klub_coord_input.isEmpty()
                                        ? 0 : klub_coord_input.toInt());
    else if (klub_route_number == -1)
        (*as)[194] = static_cast<float>(klub_input.isEmpty()
                                        ? 0 : klub_input.toInt());
    else if (klub_entry >= 0)
        (*as)[194] = static_cast<float>(klub_input.toInt());
    else
        (*as)[194] = static_cast<float>(dist_to_target);

    // 1 кгс/см2 = 0.0980665 МПа
    const double to_kgf = 1.0 / 0.0980665;
    const float tm = static_cast<float>(brake_line_pressure * to_kgf);
    (*as)[195] = tm;    // ТМ
    (*as)[196] = tm;    // УР (кабина 1)
    (*as)[197] = tm;    // УР (кабина 2)

    (*as)[199] = static_cast<float>(cur_acceleration);
}
