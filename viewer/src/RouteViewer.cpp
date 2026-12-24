#include "RouteViewer.h"

#include <algorithm>

#include "AnimatedDatabasePager.h"
#include "CfgReader.h"
#include "Logger.h"
#include "MyGui.h"
#include "NewSkybox.h"
#include "Route.h"
#include "RouteLoader.h"
#include "ScreenshotWriter.h"
// #include "Skybox.h"
#include "StationsHandler.h"
#include "Sun.h"
#include "TrafficLightsHandler.h"
#include "TrainLabelsHandler.h"
#include "UpdateControlToServerHandler.h"
#include "UpdateSoundManagerHandler.h"
#include "UpdateStatisticsHandler.h"
#include "UpdateViewerHandler.h"
#include "VehiclesHandler.h"
#include "WorldCulling.h"
#include "filesystem.h"
#include "graphics/common.h"
#include "sound-manager.h"
#include "tcp-client.h"
#include "graphics/shader_funcs.h"
#include "MouseControlHandler.h"

#include <vsg/app/CloseHandler.h>
#include <vsg/app/Viewer.h>
#include <vsg/app/CommandGraph.h>
#include <vsg/app/RenderGraph.h>
#include <vsg/app/View.h>
#include <vsg/core/Array.h>
#include <vsg/core/ConstVisitor.h>
#include <vsg/io/Options.h>
#include <vsg/io/convert_utf.h>
#include <vsg/io/read.h>
#include <vsg/lighting/AmbientLight.h>
#include <vsg/lighting/DirectionalLight.h>
#include <vsg/lighting/HardShadows.h>
#include <vsg/maths/sphere.h>
#include <vsg/maths/transform.h>
#include <vsg/maths/vec3.h>
#include <vsg/nodes/CullNode.h>
#include <vsg/nodes/PagedLOD.h>
#include <vsg/nodes/RegionOfInterest.h>
#include <vsg/nodes/StateGroup.h>
#include <vsg/state/ColorBlendState.h>
#include <vsg/state/DepthStencilState.h>
#include <vsg/state/GraphicsPipeline.h>
#include <vsg/state/InputAssemblyState.h>
#include <vsg/state/MultisampleState.h>
#include <vsg/state/RasterizationState.h>
#include <vsg/state/ShaderStage.h>
#include <vsg/state/VertexInputState.h>
#include <vsg/state/ViewDependentState.h>
#include <vsg/threading/OperationThreads.h>
#include <vsg/utils/ShaderSet.h>
#include <vsg/utils/SharedObjects.h>
#include <vsg/vk/DeviceFeatures.h>
#include <vsgImGui/RenderImGui.h>
#include <vsgImGui/SendEventsToImGui.h>
#include <vsgXchange/all.h>
#include <vsg/ui/Keyboard.h>

#include <InputRouteHandler.h>

#include "magistral-brand.h"

#include <QApplication>

#include <chrono>
#include <cstdlib>
#include <string>
#include <thread>

#include <AltSoundLocker.h>

// Полный тип vsgWin32::Win32_Window — нужен для dynamic_cast и приведения к HWND
#include <vsg/platform/win32/Win32_Window.h>

#include "magistral-window-style.h"

#include <iostream>

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QStandardPaths>
#include <QStringList>

#ifdef _WIN32
#    ifndef WIN32_LEAN_AND_MEAN
#        define WIN32_LEAN_AND_MEAN
#    endif
#    ifndef NOMINMAX
#        define NOMINMAX
#    endif
#    include <windows.h>
#endif

//------------------------------------------------------------------------------
// Сервис ДСП (deploy\ai\radio_dsp.py). Viewer запускает его повторно только
// как резерв, если лаунчер не успел: команда и режим те же.
//------------------------------------------------------------------------------
namespace
{
bool radio_pid_alive(const QString& pid_path)
{
#ifdef _WIN32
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

/// Каталог deploy\ai: вверх от рабочего каталога и от exe viewer
QString radio_ai_dir()
{
    const QStringList starts = { QDir::currentPath(),
                                 QCoreApplication::applicationDirPath(),
                                 QString::fromStdString(
                                     FileSystem::getInstance().getRouteRootDir()) };
    for (const QString& start : starts)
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
    return QDir(QCoreApplication::applicationDirPath())
        .absoluteFilePath(QStringLiteral("../ai"));
}

QString radio_python()
{
    const QByteArray override_path = qgetenv("RADIO_PYTHON");
    if (!override_path.isEmpty())
    {
        return QString::fromLocal8Bit(override_path);
    }

    const QString ai_dir = radio_ai_dir();

    // Автономная поставка: сначала встроенный Python deploy\python\pythonw.exe
    // (затем python.exe), и только потом кэш и системные пути.
    const QString portable_dir = QDir::cleanPath(
        QDir(ai_dir).absoluteFilePath(QStringLiteral("../python")));
    const QStringList portable_candidates = {
        QDir(portable_dir).absoluteFilePath(QStringLiteral("pythonw.exe")),
        QDir(portable_dir).absoluteFilePath(QStringLiteral("python.exe")),
    };
    for (const QString& candidate : portable_candidates)
    {
        if (QFileInfo::exists(candidate))
        {
            return candidate;
        }
    }

    const QString cache_path = ai_dir + QStringLiteral("/radio_python.txt");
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
    for (const QString& root : { local, profile + QStringLiteral("/AppData/Local"), pf, pf86 })
    {
        if (root.isEmpty())
        {
            continue;
        }
        for (const QString& v : versions)
        {
            QString short_v = v;
            short_v.remove(QLatin1Char('.'));
            candidates << QDir(root).absoluteFilePath(
                              QStringLiteral("Python/pythoncore-%1-64/python.exe").arg(v))
                       << QDir(root).absoluteFilePath(
                              QStringLiteral("Programs/Python/Python%1/python.exe").arg(short_v));
        }
    }

    const QStringList path_candidates = { QStringLiteral("python"), QStringLiteral("python3") };
    for (const QString& name : path_candidates)
    {
        const QString found = QStandardPaths::findExecutable(name);
        if (!found.isEmpty())
        {
            candidates << found;
        }
    }

    for (const QString& candidate : candidates)
    {
        if (QFileInfo::exists(candidate))
        {
            QFile f(cache_path);
            if (f.open(QIODevice::WriteOnly | QIODevice::Truncate))
            {
                f.write(candidate.toUtf8());
                f.close();
            }
            return candidate;
        }
    }
    return QStringLiteral("python");
}
} // namespace

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
/// Операция подключения скомпилированного подграфа в сцену.
/// Выполняется в фазе update, чтобы не пересекаться с рендером в других потоках.
struct Merge final : public vsg::Inherit<vsg::Operation, Merge>
{
    Merge(vsg::ref_ptr<vsg::Viewer> in_viewer,
          vsg::ref_ptr<vsg::Group> in_root,
          vsg::ref_ptr<vsg::Node> in_subgraph,
          const vsg::CompileResult& in_compile_result) :
        root(in_root),
        subgraph(in_subgraph),
        compile_result(in_compile_result)
    {
        viewer = in_viewer;
    }

    void run() override
    {
        // Превращаем observer_ptr в ref_ptr, чтобы проверить живость viewer'а
        if (vsg::ref_ptr<vsg::Viewer> ref_viewer = viewer;
            ref_viewer && root && subgraph)
        {
            updateViewer(*ref_viewer, compile_result);

            root->addChild(subgraph);
        }
    }

    vsg::observer_ptr<vsg::Viewer> viewer;
    vsg::ref_ptr<vsg::Group> root;
    vsg::ref_ptr<vsg::Node> subgraph;
    vsg::CompileResult compile_result;
};

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
/// Операция удаления подграфа из сцены в фазе update
struct RemoveFromParent final : public vsg::Inherit<vsg::Operation, RemoveFromParent>
{
    RemoveFromParent(vsg::ref_ptr<vsg::Group> in_parent, vsg::ref_ptr<vsg::Node> in_child)
        : parent(in_parent), child(in_child)
    {
    }

    void run() override
    {
        // vsg::Group в этой версии VSG не предоставляет removeChild() — удаляем вручную
        if (parent && child)
        {
            auto& children = parent->children;
            children.erase(std::remove(children.begin(), children.end(), child), children.end());
        }
    }

    vsg::ref_ptr<vsg::Group> parent;
    vsg::ref_ptr<vsg::Node> child;
};

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
RouteViewer::RouteViewer(QObject* parent)
    : QObject(parent)
{
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
RouteViewer::~RouteViewer() = default;

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void RouteViewer::checkPhysicalDeviceProperties()
{
    if (vsg::ref_ptr<vsg::Device> vulkan_device = window->getDevice())
    {
        if (const vsg::PhysicalDevice* phys_device = vulkan_device->getPhysicalDevice())
        {
            const VkPhysicalDeviceProperties& propeties = phys_device->getProperties();
            auto device_type_to_string = [](VkPhysicalDeviceType device_type) -> const char* {
                switch (device_type)
                {
                case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU:    return "discrete";
                case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU:  return "integrated";
                case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU:     return "virtual";
                case VK_PHYSICAL_DEVICE_TYPE_CPU:             return "CPU";
                default:                                      return "<other_type>";
                }
            };

            LOG_INFO("Using %s device: %s",
                     device_type_to_string(propeties.deviceType),
                     propeties.deviceName);

            VkPhysicalDeviceMemoryProperties memory_properties;
            vkGetPhysicalDeviceMemoryProperties(*phys_device, &memory_properties);
            for (std::uint32_t heap_idx = 0; heap_idx < VK_MAX_MEMORY_HEAPS; ++heap_idx)
            {
                const std::uint64_t memory_size = memory_properties.memoryHeaps[heap_idx].size;
                if (memory_size > 0)
                {
                    LOG_INFO("Device's memory[%u] size = %u MB", heap_idx, memory_size / 1024 / 1024);
                }
            }
        }
        else
        {
            LOG_WARN("WARN: No physical device");
        }
    }
    else
    {
        LOG_WARN("WARN: No Vulkan device");
    }
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void RouteViewer::initialize(int argc, char* argv[])
{
    loadSettings();
    LOG_INFO("Loaded settings from settings.xml");

    configureLogLevel();

    LOG_INFO("Override settings from command line");
    overrideSettingsByCommandLine(argc, argv);

    tcp_client = std::make_unique<TcpClient>(this);
    LOG_INFO("Created TcpClient");

    sound_manager = std::make_unique<SoundManager>();
    LOG_INFO("Created SoundManager");

    screenshot_writer = std::make_unique<ScreenshotWriter>("screenshot.jpg");

    traffic_lights_handler = std::make_unique<TrafficLightsHandler>();
    stations_handler = std::make_unique<StationsHandler>(settings);
    train_labels_handler = std::make_unique<TrainLabelsHandler>(settings);
    vehicles_handler = std::make_unique<VehiclesHandler>(settings, sound_manager.get());

    initVsgOptions();
    initWindowTraits();
    initWindow();
    initCamera();
    initScenegraph();
    initLights();
    initView();
    initCommandGraph();
    initViewer();

    checkPhysicalDeviceProperties();

    vehicles_handler->set_camera_pos(&lookAt->eye);

    initTcpClient();

    // Резерв: если сервис ДСП ещё не поднят лаунчером, запускаем его здесь
    ensureRadioService();

    LOG_INFO("Viewer is initialized succesfully");
}

//------------------------------------------------------------------------------
// Повторный запуск сервиса ДСП при старте кабины, если он не активен.
// Тихий фон (CREATE_NO_WINDOW), рабочий каталог deploy\ai; статус - в
// deploy\ai\radio_ctl.log.
//------------------------------------------------------------------------------
void RouteViewer::ensureRadioService()
{
#ifdef _WIN32
    const QString ai_dir = radio_ai_dir();
    const QString pid_path = ai_dir + QStringLiteral("/radio_dsp.pid");

    auto log_line = [&ai_dir](const QString& text)
    {
        QFile f(ai_dir + QStringLiteral("/radio_ctl.log"));
        if (f.open(QIODevice::WriteOnly | QIODevice::Append))
        {
            f.write(QStringLiteral("%1 viewer: %2\n")
                        .arg(QDateTime::currentDateTime().toString(Qt::ISODate), text)
                        .toUtf8());
            f.close();
        }
    };

    if (radio_pid_alive(pid_path))
    {
        LOG_INFO("Radio DSP service already running (pid file alive)");
        log_line(QStringLiteral("service already running (pid file alive)"));
        return;
    }

    const QString script = ai_dir + QStringLiteral("/radio_dsp.py");
    if (!QFileInfo::exists(script))
    {
        LOG_WARN("Radio DSP service script not found: %s", script.toUtf8().constData());
        log_line(QStringLiteral("service script not found: %1").arg(script));
        return;
    }

    // Сервис стартует в фоне: viewer не ждёт его инициализации (модели TTS
    // и Whisper загружаются сам сервис). Пустое окружение - отдельная сессия.
    const QString python = radio_python();
    const QStringList args = QStringList() << QStringLiteral("-u") << script;

    QProcess process;
    process.setProgram(python);
    process.setArguments(args);
    process.setWorkingDirectory(ai_dir);
    process.setCreateProcessArgumentsModifier(
        [](QProcess::CreateProcessArguments* cpa)
        {
            cpa->flags |= CREATE_NO_WINDOW;
            cpa->startupInfo->dwFlags |= STARTF_USESHOWWINDOW;
            cpa->startupInfo->wShowWindow = SW_HIDE;
        });
    process.startDetached();

    LOG_INFO("Radio DSP service started by viewer: %s %s", python.toUtf8().constData(),
             script.toUtf8().constData());
    log_line(QStringLiteral("start by viewer: python %1 -u %2 (startDetached)")
                 .arg(python, script));
#else
    LOG_INFO("Radio DSP service start skipped (not Windows)");
#endif
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
int RouteViewer::run()
{
    // Обрабатываем события сетевой подсистемы, дожидаемся загрузки и
    // инициализации все объектов
    constexpr int MAX_WAIT_ITERATIONS = 200; // ~20s at 100ms per iteration
    int wait_count = 0;
    while (!is_ready)
    {
        QApplication::processEvents();

        if (is_connection_abandoned)
        {
            LOG_ERROR("Cannot start rendering — no connection to simulator");
            return 1;
        }

        if (++wait_count >= MAX_WAIT_ITERATIONS)
        {
            LOG_ERROR("Timed out waiting for simulator data");
            return 1;
        }
    }

    using clock = std::chrono::steady_clock;
    using namespace std::chrono;

    auto target_frame_time = microseconds(0);
    if (!settings.vsync && settings.max_fps > 0)
    {
        target_frame_time = duration_cast<microseconds>(duration<double>(1.0 / settings.max_fps));
    }

    auto next_frame_time = clock::now();

    // Экран загрузки переключается по времени, готовность сцены не нужна
    const auto loading_started_at = clock::now();

    // Запоминаем момент старта экрана загрузки, чтобы полоса прогресса
    // равномерно заполнялась ровно за 10 секунд от реального старта загрузки.
    GUIparams->loading_started_at_sec =
        std::chrono::duration_cast<std::chrono::duration<double>>(
            loading_started_at.time_since_epoch()).count();
    GUIparams->session_loading_started_at_sec = GUIparams->loading_started_at_sec;

    // Для периодического вывода FPS в журнал
    const auto fps_log_started_at = clock::now();
    int64_t last_fps_log_second = -1;

    while (viewer->advanceToNextFrame())
    {
        try
        {
            // Ждём до точного времени начала кадра (с коррекцией дрифта)
            if (target_frame_time.count() > 0)
            {
                auto now = clock::now();
                if (now < next_frame_time)
                {
                    std::this_thread::sleep_until(next_frame_time);
                }
                else
                {
                    // Пропустили кадр — сбрасываем таймер, чтобы не копить отставание
                    next_frame_time = now;
                }
            }

            QApplication::processEvents();
            viewer->handleEvents();
            viewer->update();

            // Экран загрузки показываем ровно 10 секунд с начала отрисовки,
            // без ожидания готовности — он не должен висеть дольше
            if (GUIparams->loading_screen)
            {
                const auto shown_seconds = std::chrono::duration_cast<std::chrono::seconds>(
                    clock::now() - loading_started_at).count();

                if (shown_seconds >= 10)
                {
                    GUIparams->loading_screen = false;
                    GUIparams->status = QString("");
                    LOG_INFO("Loading screen is hidden");
                }
            }

            // Раз в 2 секунды пишем в журнал фактический FPS: по нему видно,
            // подтормаживает ли кадр при движении камеры
            if (GUIparams->statistics_handler)
            {
                const auto now_seconds = std::chrono::duration_cast<std::chrono::seconds>(
                    clock::now() - fps_log_started_at).count();
                if (now_seconds != last_fps_log_second)
                {
                    last_fps_log_second = now_seconds;
                    if (now_seconds % 2 == 0)
                    {
                        LOG_INFO("[fps] средний %.1f, минимум %.1f",
                                 GUIparams->statistics_handler->getAverageFPS(),
                                 GUIparams->statistics_handler->getLowestFPS());
                    }
                }
            }

            if (screenshot_writer && screenshot_writer->isScreeenshot())
            {
                screenshot_writer->doScreeenshot(window, options);
            }

            viewer->recordAndSubmit();
            viewer->present();

            // Планируем следующий кадр
            if (target_frame_time.count() > 0)
            {
                next_frame_time += target_frame_time;

                // Защита от спирали отставания
                auto now = clock::now();
                if (next_frame_time < now)
                {
                    next_frame_time = now;
                }
            }
        }
        catch (const vsg::Exception& e)
        {
            LOG_ERROR("Vulkan error in render loop: %s (VkResult %d)", e.message.c_str(), e.result);
            break;
        }
        catch (const std::exception& e)
        {
            LOG_ERROR("Exception in render loop: %s", e.what());
            break;
        }
    }

    return 0;
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void RouteViewer::loadSettings()
{
    const FileSystem& fs = FileSystem::getInstance();
    const std::string cfg_path = fs.getConfigDir() + fs.separator() + "settings.xml";

    CfgReader cfg;
    if (cfg.load(cfg_path.c_str()))
    {
        QString section = "Client";
        loadNetworkSettings(cfg, section);

        section = "Viewer";
        loadLoggerSettings(cfg, section);
        loadModelsSettings(cfg, section);
        loadStationsTextSettings(cfg, section);
        loadTrainLabelsTextSettings(cfg, section);
        loadWindowSettings(cfg, section);
        loadHUDSettings(cfg, section);
        loadLightSettings(cfg, section);
        loadCameraSettings(cfg, section);
        loadFreeCameraSettings(cfg, section);
        loadCabineCameraSettings(cfg, section);
        loadExternalCameraSettings(cfg, section);
        loadFollowCameraSettings(cfg, section);
    }
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void RouteViewer::configureLogLevel() const
{
    if (settings.notify_level == "INFO")
    {
        Logger::instance().level = LOG_LEVEL_INFO;
    }
    else if (settings.notify_level == "WARN")
    {
        Logger::instance().level = LOG_LEVEL_WARN;
    }
    else if (settings.notify_level == "FATAL")
    {
        Logger::instance().level = LOG_LEVEL_FATAL;
    }
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void RouteViewer::initVsgOptions()
{
    options = create_default_vsg_options();

    // Отключаем автоматическое создание узла CullNode в загружаемых моделях
    options->setValue("culling", !settings.disable_culling_node);

    // Отключение нативного загрузчика .gltf в VSG, чтобы использовать assimp
    options->setValue("disable_gltf", settings.disable_native_gltf_loader);

    GUIparams = GUIParams::create();
    GUIparams->train_profile_backward = settings.train_profile_backward;
    GUIparams->train_profile_forward = settings.train_profile_forward;

    // До первого кадра с данными окно показывает экран загрузки
    GUIparams->loading_screen = true;

    GUIparams->hud_background = ImVec4(settings.hud_background.x, settings.hud_background.y,
                                       settings.hud_background.z, settings.hud_background.w);
    GUIparams->hud_text = ImVec4(settings.hud_text.x, settings.hud_text.y,
                                 settings.hud_text.z, settings.hud_text.w);
    GUIparams->hud_button_off = ImVec4(settings.hud_button_off.x, settings.hud_button_off.y,
                                       settings.hud_button_off.z, settings.hud_button_off.w);
    GUIparams->hud_button_on = ImVec4(settings.hud_button_on.x, settings.hud_button_on.y,
                                      settings.hud_button_on.z, settings.hud_button_on.w);
    GUIparams->hud_button_hovered = ImVec4(settings.hud_button_hovered.x, settings.hud_button_hovered.y,
                                           settings.hud_button_hovered.z, settings.hud_button_hovered.w);
    GUIparams->hud_button_inactive = ImVec4(settings.hud_button_inactive.x, settings.hud_button_inactive.y,
                                            settings.hud_button_inactive.z, settings.hud_button_inactive.w);
    GUIparams->hud_button_inactive_text = ImVec4(settings.hud_button_inactive_text.x, settings.hud_button_inactive_text.y,
                                                 settings.hud_button_inactive_text.z, settings.hud_button_inactive_text.w);

    GUIparams->hud_current_train = ImVec4(settings.hud_current_train.x, settings.hud_current_train.y,
                                          settings.hud_current_train.z, settings.hud_current_train.w);
    GUIparams->hud_controlled_train = ImVec4(settings.hud_controlled_train.x, settings.hud_controlled_train.y,
                                             settings.hud_controlled_train.z, settings.hud_controlled_train.w);
    GUIparams->hud_warning_text = ImVec4(settings.hud_warning_text.x, settings.hud_warning_text.y,
                                         settings.hud_warning_text.z, settings.hud_warning_text.w);
    GUIparams->hud_timetable_delay = ImVec4(settings.hud_timetable_delay.x, settings.hud_timetable_delay.y,
                                            settings.hud_timetable_delay.z, settings.hud_timetable_delay.w);
    GUIparams->hud_timetable_past = ImVec4(settings.hud_timetable_past.x, settings.hud_timetable_past.y,
                                           settings.hud_timetable_past.z, settings.hud_timetable_past.w);
    GUIparams->hud_timetable_current = ImVec4(settings.hud_timetable_current.x, settings.hud_timetable_current.y,
                                              settings.hud_timetable_current.z, settings.hud_timetable_current.w);
    GUIparams->hud_timetable_future = ImVec4(settings.hud_timetable_future.x, settings.hud_timetable_future.y,
                                              settings.hud_timetable_future.z, settings.hud_timetable_future.w);

    GUIparams->hud_train_profile_grid = ImVec4(settings.hud_train_profile_grid.x, settings.hud_train_profile_grid.y,
                                               settings.hud_train_profile_grid.z, settings.hud_train_profile_grid.w);
    GUIparams->hud_train_profile_grid_label = ImVec4(settings.hud_train_profile_grid_label.x, settings.hud_train_profile_grid_label.y,
                                                     settings.hud_train_profile_grid_label.z, settings.hud_train_profile_grid_label.w);
    GUIparams->hud_train_profile_baseline = ImVec4(settings.hud_train_profile_baseline.x, settings.hud_train_profile_baseline.y,
                                                   settings.hud_train_profile_baseline.z, settings.hud_train_profile_baseline.w);
    GUIparams->hud_train_profile_curve = ImVec4(settings.hud_train_profile_curve.x, settings.hud_train_profile_curve.y,
                                                settings.hud_train_profile_curve.z, settings.hud_train_profile_curve.w);
    GUIparams->hud_train_profile_uncontrolled = ImVec4(settings.hud_train_profile_uncontrolled.x, settings.hud_train_profile_uncontrolled.y,
                                                        settings.hud_train_profile_uncontrolled.z, settings.hud_train_profile_uncontrolled.w);
    GUIparams->hud_train_profile_current = ImVec4(settings.hud_train_profile_current.x, settings.hud_train_profile_current.y,
                                                  settings.hud_train_profile_current.z, settings.hud_train_profile_current.w);
    GUIparams->hud_train_profile_controlled = ImVec4(settings.hud_train_profile_controlled.x, settings.hud_train_profile_controlled.y,
                                                      settings.hud_train_profile_controlled.z, settings.hud_train_profile_controlled.w);
    GUIparams->hud_train_profile_station_text = ImVec4(settings.hud_train_profile_station_text.x, settings.hud_train_profile_station_text.y,
                                                       settings.hud_train_profile_station_text.z, settings.hud_train_profile_station_text.w);
    GUIparams->hud_train_profile_signal_body = ImVec4(settings.hud_train_profile_signal_body.x, settings.hud_train_profile_signal_body.y,
                                                      settings.hud_train_profile_signal_body.z, settings.hud_train_profile_signal_body.w);
    GUIparams->hud_train_profile_signal_letter = ImVec4(settings.hud_train_profile_signal_letter.x, settings.hud_train_profile_signal_letter.y,
                                                        settings.hud_train_profile_signal_letter.z, settings.hud_train_profile_signal_letter.w);
    GUIparams->hud_train_profile_speed_limit_border = ImVec4(settings.hud_train_profile_speed_limit_border.x, settings.hud_train_profile_speed_limit_border.y,
                                                             settings.hud_train_profile_speed_limit_border.z, settings.hud_train_profile_speed_limit_border.w);
    GUIparams->hud_train_profile_speed_limit_fill = ImVec4(settings.hud_train_profile_speed_limit_fill.x, settings.hud_train_profile_speed_limit_fill.y,
                                                           settings.hud_train_profile_speed_limit_fill.z, settings.hud_train_profile_speed_limit_fill.w);
    GUIparams->hud_train_profile_speed_limit_text = ImVec4(settings.hud_train_profile_speed_limit_text.x, settings.hud_train_profile_speed_limit_text.y,
                                                           settings.hud_train_profile_speed_limit_text.z, settings.hud_train_profile_speed_limit_text.w);
    GUIparams->hud_train_profile_speed_limit_bg = ImVec4(settings.hud_train_profile_speed_limit_bg.x, settings.hud_train_profile_speed_limit_bg.y,
                                                         settings.hud_train_profile_speed_limit_bg.z, settings.hud_train_profile_speed_limit_bg.w);
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
VkFormat getDepthFormat(int idx)
{
    switch (idx)
    {
    case 0:
        return VK_FORMAT_D16_UNORM;
    case 1:
        return VK_FORMAT_D24_UNORM_S8_UINT;
    case 2:
        return VK_FORMAT_D32_SFLOAT;
    case 3:
        return VK_FORMAT_D32_SFLOAT_S8_UINT;
    }

    return VK_FORMAT_D16_UNORM;
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
vsg::ref_ptr<vsg::WindowTraits> RouteViewer::createWindowTraits(const std::string& title) const
{
    auto samples_bit_flag = [](int s) -> VkSampleCountFlags
    {
        if (s > 7)
        {
            return VK_SAMPLE_COUNT_8_BIT;
        }
        else if (s > 3)
        {
            return VK_SAMPLE_COUNT_4_BIT;
        }
        else if (s > 1)
        {
            return VK_SAMPLE_COUNT_2_BIT;
        }
        else
        {
            return VK_SAMPLE_COUNT_1_BIT;
        }
    };

    // std::uint32_t vulkan_version;
    // vkEnumerateInstanceVersion(&vulkan_version);

    auto traits = vsg::WindowTraits::create();
    traits->x = settings.x;
    traits->y = settings.y;
    traits->width = settings.width;
    traits->height = settings.height;
    // traits->vulkanVersion = vulkan_version; // VSG и так берет самую новую версию
    // traits->swapchainPreferences.imageCount = 3;
    traits->screenNum = settings.screen_number;
    traits->fullscreen = settings.fullscreen;
    // Заголовок окна viewer — только латиница. Кириллицу нельзя передавать
    // через VSG: окно создаётся через CreateWindowExA, и UTF-8 перекодируется
    // по системной ANSI-кодовой странице, что даёт "кракозябры".
    // Точный заголовок и иконка ставятся напрямую WinAPI после создания окна
    // (см. applyMagistralWindowStyle в initWindow).
    traits->windowTitle = "MAGISTRAL";
    traits->decoration = settings.window_decoration;
    traits->samples = samples_bit_flag(settings.samples);

    traits->depthFormat = getDepthFormat(settings.depthFormat);

    traits->debugLayer = settings.enableDebugLayer;
    traits->debugUtils = settings.enableDebugUtils;

    // Настройка вертикальной синхронизации (упрощенно - вкл/выкл)
    // MAILBOX = triple-buffered, no tearing, no stall on missed vsync
    // FIFO = double-buffered, waits for next vsync on miss (causes hitching)
    // IMMEDIATE = no sync at all (tearing)
    if (settings.vsync)
    {
        if (settings.max_fps <= 0)
        {
            traits->swapchainPreferences.presentMode = VK_PRESENT_MODE_MAILBOX_KHR;
        }
        else
        {
            traits->swapchainPreferences.presentMode = VK_PRESENT_MODE_FIFO_KHR;
        }
    }
    else
    {
        traits->swapchainPreferences.presentMode = VK_PRESENT_MODE_IMMEDIATE_KHR;
    }

    // auto deviceFeatures = traits->deviceFeatures = vsg::DeviceFeatures::create(); // VSG и так создает deviceFeatures по умолчанию
    // deviceFeatures->get().samplerAnisotropy = VK_TRUE;                          // и выставляет samplerAnisotropy в true

    auto deviceFeatures = traits->deviceFeatures;
    deviceFeatures->get().depthClamp = VK_TRUE;

    return traits;
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void RouteViewer::initWindowTraits()
{
    windowTraits = createWindowTraits(settings.name);
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void RouteViewer::initWindow(bool try_screenNum_exception)
{
    try
    {
        window = vsg::Window::create(windowTraits);
        // Получаем инстанс Vulkan от созданного окна
        auto instance = window->getOrCreateInstance();
        // ОБЯЗАТЕЛЬНО создаем поверхность рендеринга!!!
        auto surface = window->getOrCreateSurface();
        // Поучаем список физических устройств
        auto physDevs = instance->getPhysicalDevices();

        // Пытаемся найти GPU по аппаратному ID (vendor + device)
        vsg::ref_ptr<vsg::PhysicalDevice> physDev;
        bool found_by_id = false;

        if (settings.physical_device_vendor_id != 0 && settings.physical_device_device_id != 0)
        {
            for (auto& dev : physDevs)
            {
                auto props = dev->getProperties();
                if (props.vendorID == settings.physical_device_vendor_id &&
                    props.deviceID == settings.physical_device_device_id)
                {
                    physDev = dev;
                    found_by_id = true;
                    break;
                }
            }
        }

        // Fallback на старый индекс, если не нашли по ID
        if (!found_by_id)
        {
            if (settings.physical_device < 0 || settings.physical_device > static_cast<int>(physDevs.size()) - 1)
            {
                settings.physical_device = 0;
            }
            physDev = physDevs[settings.physical_device];
        }

        auto props = physDev->getProperties();
        GUIparams->physicalDeviceName = QString(props.deviceName);

        // Устанавливаем устройство из настроек
        window->setPhysicalDevice(physDev);

        lockAltSound(window.get());

#ifdef _WIN32
        // Заголовок и иконка окна — напрямую WinAPI на нативное окно VSG
        // (HWND получаем так же, как в AltSoundLocker).
        if (auto win32window = dynamic_cast<vsgWin32::Win32_Window*>(window.get()))
        {
            HWND hWnd = *win32window;
            applyMagistralWindowStyle(hWnd, MAGISTRAL_VIEWER_TITLE_W, MAGISTRAL_ICON_ID);
        }
#endif
    }
    catch (const vsg::Exception& exception)
    {
        if ((exception.result == VK_ERROR_INVALID_EXTERNAL_HANDLE) && try_screenNum_exception)
        {
            LOG_WARN(exception.message.c_str());
            LOG_WARN("Try to use default display...");
            windowTraits->screenNum = -1;
            try
            {
                window = vsg::Window::create(windowTraits);
                lockAltSound(window.get());

#ifdef _WIN32
                if (auto win32window = dynamic_cast<vsgWin32::Win32_Window*>(window.get()))
                {
                    HWND hWnd = *win32window;
                    applyMagistralWindowStyle(hWnd, MAGISTRAL_VIEWER_TITLE_W, MAGISTRAL_ICON_ID);
                }
#endif
            }
            catch (const vsg::Exception& e2)
            {
                LOG_FATAL(e2.message.c_str());
                LOG_FATAL("Fail to create window on fallback display");
                exit(1);
            }
        }
        else
        {
            LOG_FATAL(exception.message.c_str());
            LOG_FATAL("Fail to create window");
            exit(1);
        }
    }
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void RouteViewer::initCamera()
{
    const double windowWidth = static_cast<double>(window->extent2D().width);
    const double windowHeight = static_cast<double>(window->extent2D().height);
    const double aspectRatio = windowWidth / windowHeight;

    auto perspective = vsg::Perspective::create(
        settings.fovy,
        aspectRatio,
        settings.zNear,
        settings.view_distance
    );

    const vsg::dvec3 route_start_point(0.0, 750.0, 0.0);
    const vsg::dvec3 eye = route_start_point + settings.free_cam_start;
    const vsg::dvec3 center = eye + vsg::dvec3(0.0, 1.0, 0.0);

    lookAt = vsg::LookAt::create(eye, center, vsg::dvec3(0.0, 0.0, 1.0));

    camera = vsg::Camera::create(perspective, lookAt, vsg::ViewportState::create(window->extent2D()));
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void RouteViewer::initScenegraph()
{
    root = vsg::Group::create();

    world_culling = WorldCulling::create(settings.culling_tiles_size_0, settings.culling_tiles_size_1);
    root->addChild(world_culling->world_root);

    // Модель неба - создаём в первую очередь,
    // до всего остального в сцене и до компиляции вьювера
    FileSystem& fs = FileSystem::getInstance();
    const std::string cfg_path = fs.getConfigDir() + fs.separator() + "skybox.xml";

    // Skybox* skybox = new Skybox(cfg_path, options);
    // GUIparams->skybox = skybox;
    // GUIparams->skybox_texture_data = skybox->getDefaultTexture();
    // GUIparams->skybox_textures = skybox->getTextures();

    // if (skybox->getNode())
    // {
    //     // root->addChild(skybox->getNode());
    // }

    skybox = std::make_unique<NewSkybox>(cfg_path, options);
    GUIparams->new_skybox = skybox.get();

    if (auto node = skybox->getNode())
    {
        root->addChild(node);
    }
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void RouteViewer::initLights()
{
    configureShaders();

    // Если тени включены, создаём настройки с количеством каскадов
    if (settings.shadow)
    {
        shadowSettings = vsg::HardShadows::create(settings.shadow_cascade);

        // Округляем разрешение карт теней до степени двойки
        // в разумных пределах от 2^8 (256x256) до 2^16 (65536x65536)
        int power_of_two = 8;
        while ((power_of_two < 16)
               && (settings.shadow_resolution > std::pow(2, power_of_two)))
        {
            ++power_of_two;
        }
        settings.shadow_resolution = std::pow(2, power_of_two);
    }

    // Настраиваем область отрисовки теней
    shadow_region = vsg::RegionOfInterest::create();
    shadow_region->points.resize(5);

    root->addChild(shadow_region);

    // Освещение
    sun = Sun::create(lookAt->eye, settings.ambient_intensity, settings.sun_intensity);
    root->addChild(sun);
    GUIparams->sun = sun;

    // Настраиваем общее освещение
    sun->ambient->color = vsg::vec3(settings.ambient_color);

    // Настраиваем солнечное освещение
    sun->sun->color = vsg::vec3(settings.sun_color);
    sun->sun->shadowSettings = shadowSettings;
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void RouteViewer::configureShaders()
{
    // За основу берём встроенные комплекты вершинного и фрагментного шейдера
    auto flat_shader = vsg::createFlatShadedShaderSet(options);
    auto pbr_shader = vsg::createPhysicsBasedRenderingShaderSet(options);
    auto phong_shader = vsg::createPhongShaderSet(options);

    // Загружаем свои варианты вершинного и фрагментного шейдера вместо встроенного
    FileSystem& fs = FileSystem::getInstance();
    const std::string shaders_dir_path = fs.getDataDir() + fs.separator() + "shaders";

    const auto vertex_shader = read_shader(shaders_dir_path.c_str(), "standard.vert", options);

    configure_shader_set(shaders_dir_path.c_str(), vertex_shader,
        "standard_flat_shaded.frag", options, "flat", flat_shader);
    configure_shader_set(shaders_dir_path.c_str(), vertex_shader,
        "standard_pbr.frag", options, "PBR", pbr_shader);
    configure_shader_set(shaders_dir_path.c_str(), vertex_shader,
        "standard_phong.frag", options, "Phong", phong_shader);

    // Можем по своему настроить стадии графического конвейера
    auto vertexInputState = vsg::VertexInputState::create();
    auto inputAssemblyState = vsg::InputAssemblyState::create();
    auto rasterizationState = vsg::RasterizationState::create();
    auto colorBlendState = vsg::ColorBlendState::create();
    auto depthStencilState = vsg::DepthStencilState::create();
    auto multisampleState = vsg::MultisampleState::create();

    // Рисуем текстуры на обеих сторонах полигонов
    if (settings.draw_models_two_sided)
    {
        rasterizationState->cullMode = VK_CULL_MODE_NONE;
    }

    // Включаем отображение объектов за плоскостями отсечения
    // для корректной работы теней от объектов за пределами вида камеры
    if (settings.shadow)
    {
        rasterizationState->depthClampEnable = VK_TRUE;
    }

    colorBlendState->attachments = {
        {
            true,                               // blending enabled
            VK_BLEND_FACTOR_SRC_ALPHA,          // srcColorBlendFactor
            VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,// dstColorBlendFactor
            VK_BLEND_OP_ADD,                    // colorBlendOp
            VK_BLEND_FACTOR_ONE,                // srcAlphaBlendFactor
            VK_BLEND_FACTOR_ZERO,               // dstAlphaBlendFactor
            VK_BLEND_OP_ADD,                    // alphaBlendOp
            VK_COLOR_COMPONENT_R_BIT |
                VK_COLOR_COMPONENT_G_BIT |
                VK_COLOR_COMPONENT_B_BIT |
                VK_COLOR_COMPONENT_A_BIT
        }
    };

    vsg::GraphicsPipelineStates defaultGraphicsPipelineStates = {
        vertexInputState,
        inputAssemblyState,
        rasterizationState,
        colorBlendState,
        depthStencilState,
        multisampleState
    };

    flat_shader->defaultGraphicsPipelineStates = defaultGraphicsPipelineStates;
    pbr_shader->defaultGraphicsPipelineStates = defaultGraphicsPipelineStates;
    phong_shader->defaultGraphicsPipelineStates = defaultGraphicsPipelineStates;

#if 0
    // запись шейдеров в файл
        std::string file;

        file = shaders_dir_path + fs.separator() + "~custom_flat.vsgt";
        vsg::write(flat_shader, file, options);

        file = shaders_dir_path + fs.separator() + "~custom_pbr.vsgt";
        vsg::write(pbr_shader, file, options);

        file = shaders_dir_path + fs.separator() + "~custom_phong.vsgt";
        vsg::write(phong_shader, file, options);

        file = shaders_dir_path + fs.separator() + "~default_flat.vsgt";
        vsg::ref_ptr<vsg::ShaderSet> flat_default = vsg::createFlatShadedShaderSet();
        vsg::write(flat_default, file, options);

        file = shaders_dir_path + fs.separator() + "~default_pbr.vsgt";
        vsg::ref_ptr<vsg::ShaderSet> pbr_default = vsg::createPhysicsBasedRenderingShaderSet();
        vsg::write(pbr_default, file, options);

        file = shaders_dir_path + fs.separator() + "~default_phong.vsgt";
        vsg::ref_ptr<vsg::ShaderSet> phong_default = vsg::createPhongShaderSet();
        vsg::write(phong_default, file, options);

        exit(0);
#endif

    // Добавляем шейдеры в стандартные опции
    options->shaderSets.clear();
    options->shaderSets["flat"] = flat_shader;
    options->shaderSets["pbr"] = pbr_shader;
    options->shaderSets["phong"] = phong_shader;
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void RouteViewer::initView()
{
    constexpr double maxShadowDistance = 1e8;
    constexpr double shadowMapBias = 0.005;
    constexpr double lambda = 0.25;

    view = vsg::View::create();
    view->camera = camera;
    view->viewDependentState->maxShadowDistance = maxShadowDistance;
    view->viewDependentState->shadowMapBias = shadowMapBias;
    view->viewDependentState->lambda = lambda;
    view->addChild(root);
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void RouteViewer::initCommandGraph()
{
    auto renderGraph = vsg::RenderGraph::create(window, view);

    auto renderImGui = vsgImGui::RenderImGui::create(window, MyGui::create(GUIparams, options));
    renderGraph->addChild(renderImGui);

    commandGraph = vsg::CommandGraph::create(window, renderGraph);
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void RouteViewer::initViewer()
{
    viewer = vsg::Viewer::create();

    viewer->addWindow(window);

    auto keyboard = vsg::Keyboard::create();

    auto upd_server_control = UpdateControlToServerHandler::create(tcp_client.get());

    input_route_handler = InputRouteHandler::create();
    input_route_handler->setKeyboard(keyboard);

    // Создаем обработчик мышки
    mouse_control_handler = MouseControlHandler::create(camera,
                                                        keyboard,
                                                        vehicles_handler.get());

    upd_viewer_handler = UpdateViewerHandler::create(
        upd_server_control,
        camera,
        keyboard,
        shadow_region,
        screenshot_writer.get(),
        traffic_lights_handler.get(),
        train_labels_handler.get(),
        vehicles_handler.get(),
        sound_manager.get(),
        settings
    );

    upd_viewer_handler->setKeyboard(keyboard);

    auto upd_sound_manager_handler = UpdateSoundManagerHandler::create(lookAt, sound_manager.get());
    auto upd_statistis_handler = UpdateStatisticsHandler::create();

    auto close_viewer_handler = vsg::CloseHandler::create(viewer);
    close_viewer_handler->closeKey = vsg::KEY_Undefined;

    connect(vehicles_handler.get(), &VehiclesHandler::sigCurrentVehicleChanged,
            this, &RouteViewer::slotOnCurrentVehicleChanged);

    viewer->addEventHandler(vsgImGui::SendEventsToImGui::create());
    viewer->addEventHandler(mouse_control_handler);
    viewer->addEventHandler(upd_server_control);
    viewer->addEventHandler(upd_viewer_handler);
    viewer->addEventHandler(upd_sound_manager_handler);
    viewer->addEventHandler(upd_statistis_handler);
    viewer->addEventHandler(close_viewer_handler);
    viewer->addEventHandler(input_route_handler);

    viewer->assignRecordAndSubmitTaskAndPresentation({commandGraph});

    // Перед компиляцией вьювера подсовываем ему наш кастомный DatabasePager
    vsg::ref_ptr<AnimatedDatabasePager> databasePager = AnimatedDatabasePager::create();
    databasePager->targetMaxNumPagedLODWithHighResSubgraphs = settings.targetPagedLODs;
    databasePager->cullingScreenHeightRatio = settings.cullingScreenHeightRatio;
    for (auto& task : viewer->recordAndSubmitTasks)
    {
        task->databasePager = databasePager;
    }

    // Перед компиляцией вьювера применяем некоторые настройки
    auto resourceHints = vsg::ResourceHints::create();
    // Указываем количество потоков чтения 3d-моделей
    uint32_t numThreads = std::max(1u, std::thread::hardware_concurrency() / 2);
    uint32_t numReadThreads = std::min(settings.read_threads, numThreads);
    resourceHints->numDatabasePagerReadThreads = numReadThreads;
    // Указываем разрешение карты теней
    resourceHints->shadowMapSize = {static_cast<uint32_t>(settings.shadow_resolution),
                                    static_cast<uint32_t>(settings.shadow_resolution)};
    // Указываем допустимое количество источников света
    resourceHints->numLightsRange = {static_cast<uint32_t>(settings.num_lights),
                                     static_cast<uint32_t>(settings.num_lights + 1)};
    auto compileResult = viewer->compile(resourceHints);
    if (!compileResult)
    {
        LOG_WARN("Viewer compile returned empty result — some resources may not have been compiled");
    }

    // Задаем лимит выделение видеопамяти (для разработчиков! отладка работы на слабых системах!)
    auto device = window->getDevice();
    auto memPolls = device->deviceMemoryBufferPools.ref_ptr();

    if (memPolls)
    {
        memPolls->allocatedMemoryLimit = std::clamp(settings.allocatedMemoryLimit, 0.0, 1.0);
    }

    // Создаём вспомогательные потоки для чтения текстур 3d-моделей
    uint32_t numOpThreads = std::min(settings.operation_threads, numThreads);
    if (numOpThreads)
    {
        options->operationThreads = vsg::OperationThreads::create(numOpThreads, viewer->status);
    }

    GUIparams->viewer = viewer;
    GUIparams->vehicles_handler = vehicles_handler.get();
    GUIparams->viewer_handler = upd_viewer_handler.get();
    GUIparams->statistics_handler = upd_statistis_handler.get();
    GUIparams->controls_handler = upd_server_control.get();
    GUIparams->traffic_lights_handler = traffic_lights_handler.get();
    GUIparams->stations_handler = stations_handler.get();
    GUIparams->train_labels_handler = train_labels_handler.get();

    is_ready = true;
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void RouteViewer::initTcpClient()
{
    LOG_INFO("Starting init TCP-client");

    connect(tcp_client.get(), &TcpClient::connected, this, &RouteViewer::slotConnectedToSimulator);
    connect(tcp_client.get(), &TcpClient::setRouteInfo, this, &RouteViewer::slotGetRouteInfoData);
    connect(tcp_client.get(), &TcpClient::setSignalsData, this, &RouteViewer::slotGetSignalsData);
    connect(tcp_client.get(), &TcpClient::setStationsData, this, &RouteViewer::slotGetStationsData);
    connect(tcp_client.get(), &TcpClient::setVehiclesInfo, this, &RouteViewer::slotGetVehicleInfoData);
    connect(tcp_client.get(), &TcpClient::sendLogMessage, this, &RouteViewer::slotRecvLogMessage);
    connect(tcp_client.get(), &TcpClient::connectionAbandoned, this, [this]() {
        LOG_ERROR("Connection to simulator abandoned — exiting viewer");
        is_connection_abandoned = true;
    });

    tcp_client->init(settings.tcp_config);

    GUIparams->tcp_client = tcp_client.get();

    LOG_INFO("TCP-client is initialized...OK");
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
bool RouteViewer::loadRoute()
{
    if (settings.route_dir_name.empty())
    {
        LOG_ERROR("Route directory name is empty");
        return false;
    }

    FileSystem& fs = FileSystem::getInstance();
    const std::string route_dir_path = fs.combinePath(fs.getRouteRootDir(), settings.route_dir_name);
    settings.route_dir_full_path = route_dir_path;

    // Загрузка информации о моделях в маршруте
    Route route;

    RouteLoader loader(settings.route_dir_full_path);
    loader.read_description();
    loader.parse_objects_ref(route);
    loader.parse_route_map(route);

    // Создание PagedLOD для моделей в маршруте
    for (auto& [label, transforms] : route.route_map)
    {
        auto found_it = route.object_ref.find(label);
        if (found_it == route.object_ref.end())
        {
            continue;
        }

        const std::string model_filename_path = route_dir_path + found_it->second;
        if (!vsg::fileExists(model_filename_path))
        {
            LOG_WARN("Fail to find file: %s", model_filename_path.c_str());
            continue;
        }

        {
            auto pagedLOD = vsg::PagedLOD::create();
            pagedLOD->bound = vsg::dsphere(vsg::dvec3(0.0, 0.0, 0.0), settings.view_distance);
            pagedLOD->children[0] = vsg::PagedLOD::Child{0.0, {}};
            pagedLOD->filename = model_filename_path;
            pagedLOD->options = options;

            for (auto& transform : transforms)
            {
                vsg::vec3& rotation_deg = transform.rotation_deg;

                auto matrix = vsg::MatrixTransform::create();
                rotation_deg.x = -vsg::radians(rotation_deg.x);
                rotation_deg.y = -vsg::radians(rotation_deg.y);
                rotation_deg.z = -vsg::radians(rotation_deg.z);

                auto rotate_x = vsg::rotate(rotation_deg.x, vsg::vec3(1.0f, 0.0f, 0.0f));
                auto rotate_y = vsg::rotate(rotation_deg.y, vsg::vec3(0.0f, 1.0f, 0.0f));
                auto rotate_z = vsg::rotate(rotation_deg.z, vsg::vec3(0.0f, 0.0f, 1.0f));
                auto translate = vsg::translate(transform.translation);

                matrix->matrix = translate * rotate_z * rotate_y * rotate_x;
                matrix->addChild(pagedLOD);

                vsg::dvec3 position = vsg::dvec3(matrix->matrix[3][0], matrix->matrix[3][1], matrix->matrix[3][2]);
                world_culling->add(position, matrix);
            }
        }
    }

    route.object_ref.clear();
    route.route_map.clear();

    return true;
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void RouteViewer::slotRecvLogMessage(QString msg)
{
    LOG_INFO("%s", msg.toStdString().c_str());

    // Служебные сообщения симулятора остаются в журнале, но не выводятся
    // в интерфейс: раньше они всплывали поверх кабины и экрана загрузки
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void RouteViewer::slotConnectedToSimulator()
{
    LOG_INFO("Connected to server...OK");
    LOG_INFO("Send request for route info");
    tcp_client->sendRequest(STYPE_REQUEST_ROUTE_INFO);

    LOG_INFO("Send request for stations data");
    tcp_client->sendRequest(STYPE_REQUEST_STATIONS_DATA);
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void RouteViewer::slotGetRouteInfoData(QByteArray &data)
{
    if (is_route)
    {
        LOG_WARN("Get route info again");
        return;
    }
    is_route = true;

    // Строку статуса не выставляем: во время загрузки показывается
    // отдельный экран, а после неё всплывающее окошко не нужно
    simulator_route_info_t route_info;
    route_info.deserialize(data);
    settings.route_dir_name = route_info.route_dir_name.toStdString();
    GUIparams->scenario_name = route_info.scenario_name;
    LOG_INFO("Get route directory name: %s", settings.route_dir_name.c_str());

    loadRoute();

    GUIparams->latitude = route_info.latitude;
    GUIparams->longitude = route_info.longitude;

    LOG_INFO("Send request for signals data");
    tcp_client->sendRequest(STYPE_REQUEST_SIGNALS_DATA);
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void RouteViewer::slotGetSignalsData(QByteArray &sig_data)
{
    LOG_INFO("Got signals data from server");
    if (is_signals)
    {
        LOG_WARN("Get signals data again");
        return;
    }
    is_signals = true;

    is_signals = traffic_lights_handler->load(sig_data, settings.route_dir_full_path,
                                              world_culling, options);

    connect(tcp_client.get(), &TcpClient::updateSignal,
            traffic_lights_handler.get(), &TrafficLightsHandler::slotUpdateSignal);

    LOG_INFO("Send request for vehicles info");
    tcp_client->sendRequest(STYPE_REQUEST_VEHICLES_INFO);
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void RouteViewer::slotGetStationsData(QByteArray &stations_data)
{
    LOG_INFO("Got stations data from server (%lld bytes)",
             static_cast<long long>(stations_data.size()));

    if (is_stations)
    {
        LOG_WARN("Get stations data again");
        return;
    }
    is_stations = true;

    if (!stations_handler->load(stations_data, options))
    {
        LOG_WARN("Fail to load stations data");
        return;
    }

    stations_handler->setVisible(GUIparams->is_show_HUD && GUIparams->hud_show_stations);

    auto stations_node = stations_handler->getRootNode();

    // Компилируем подграф до подключения его в сцену
    if (!viewer->compileManager)
    {
        LOG_ERROR("No compile manager in viewer");
        return;
    }

    auto compile_result = viewer->compileManager->compile(stations_node);
    if (!compile_result)
    {
        LOG_ERROR("Fail to compile stations scene graph (VkResult %d)",
                  compile_result.result);
        return;
    }

    // Подключаем подграф в сцену и обновляем viewer в фазе update
    viewer->addUpdateOperation(
        Merge::create(viewer, root, stations_node, compile_result),
        vsg::UpdateOperations::ONE_TIME);
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void RouteViewer::slotGetVehicleInfoData(QByteArray &data)
{
    if (is_vehicles)
    {
        LOG_WARN("Get vehicles info again");
        return;
    }

    is_vehicles = vehicles_handler->load(data, settings, options);

    slotOnCurrentVehicleChanged(vehicles_handler->getCurrentVehicleIndex(), -1);

    // Данные пришли: маршрут, станции, светофоры и ПЕ. Строку статуса
    // не выставляем — во время загрузки показывается отдельный экран
    GUIparams->status = QString("");

    if (!is_vehicles)
    {
        return;
    }

    connect(tcp_client.get(), &TcpClient::setTrainInfo,
            vehicles_handler.get(), &VehiclesHandler::slotGetTrainsData);

    // Слот вызывается после slotGetTrainsData (порядок подключения сохраняется),
    // поэтому данные о поездах уже десериализованы в vehicles_handler
    connect(tcp_client.get(), &TcpClient::setTrainInfo,
            this, &RouteViewer::slotGetTrainsData);

    // Position and state data use DirectConnection — the SPSC ring buffer
    // and atomic flags make these safe without locks
    connect(tcp_client.get(), &TcpClient::setVehiclesPositions,
            vehicles_handler.get(), &VehiclesHandler::slotGetVehiclesPosData, Qt::DirectConnection);

    connect(tcp_client.get(), &TcpClient::setVehiclesData,
            vehicles_handler.get(), &VehiclesHandler::slotGetVehiclesStateData, Qt::DirectConnection);

    connect(tcp_client.get(), &TcpClient::setVehicleControlled,
            vehicles_handler.get(), &VehiclesHandler::slotGetVehicleControlled);

    connect(vehicles_handler.get(), &VehiclesHandler::sigSendVehicleControlCommand,
            tcp_client.get(), &TcpClient::slotSendVehicleControlCommand);

    connect(tcp_client.get(), &TcpClient::setTrainProfile,
            vehicles_handler.get(), &VehiclesHandler::slotGetTrainProfileData, Qt::DirectConnection);

    connect(vehicles_handler.get(), &VehiclesHandler::updated,
            this, &RouteViewer::slotUpdated);

    root->addChild(vehicles_handler->getExterior());

    LOG_INFO("Send request for continuous vehicles update");
    tcp_client->sendRequest(STYPE_REQUEST_TRAINS_UPDATE);
    tcp_client->sendRequest(STYPE_REQUEST_VEHICLES_POS_UPDATE, static_cast<double>(settings.vehicles_pos_update_interval) * 0.001);
    tcp_client->sendRequest(STYPE_REQUEST_VEHICLES_STATE_UPDATE, static_cast<double>(settings.vehicles_state_update_interval) * 0.001);
    tcp_client->sendRequest(STYPE_REQUEST_VEHICLE_CONTROLLED_UPDATE, static_cast<double>(settings.vehicle_controled_update_interval) * 0.001);
    tcp_client->sendTrainProfileRequest(static_cast<double>(settings.train_profile_update_interval) * 0.001,
                                        settings.train_profile_backward,
                                        settings.train_profile_forward);

    // Данные о ПЕ пришли, модель читается с диска в фоновом потоке.
    // Экран загрузки держим, пока эта загрузка не закончится
    is_data_ready = true;
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void RouteViewer::slotGetTrainsData(QByteArray &data)
{
    if (!is_vehicles || !train_labels_handler || !viewer || !root)
        return;

    // Данные о поездах уже десериализованы в vehicles_handler
    const auto& trains = vehicles_handler->getTrainsInfo();
    if (trains.empty())
        return;

    // Подписи уже созданы, список поездов не изменился — выходим
    if (train_labels_node && !train_labels_handler->needRebuild(trains))
        return;

    if (!train_labels_handler->setup(options, trains))
    {
        LOG_WARN("Fail to create train name labels");
        return;
    }

    auto new_node = train_labels_handler->getRootNode();

    // Удаляем старый подграф подписей из сцены
    if (train_labels_node)
    {
        viewer->addUpdateOperation(
            RemoveFromParent::create(root, train_labels_node),
            vsg::UpdateOperations::ONE_TIME);
    }

    if (!viewer->compileManager)
    {
        LOG_ERROR("No compile manager in viewer");
        return;
    }

    auto compile_result = viewer->compileManager->compile(new_node);
    if (!compile_result)
    {
        LOG_ERROR("Fail to compile train name labels (VkResult %d)",
                  compile_result.result);
        return;
    }

    // Подключаем подграф в сцену и обновляем viewer в фазе update
    viewer->addUpdateOperation(
        Merge::create(viewer, root, new_node, compile_result),
        vsg::UpdateOperations::ONE_TIME);

    train_labels_node = new_node;

    train_labels_handler->setVisible(GUIparams->is_show_HUD && GUIparams->hud_show_train_labels);
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void RouteViewer::slotUpdated()
{
    // Камера в кабину ПЕ через фиктивное нажатие F1
    vsg::KeyPressEvent keyPress(window, viewer->getFrameStamp()->time, vsg::KEY_F1, vsg::KEY_F1, vsg::MODKEY_OFF);
    upd_viewer_handler->apply(keyPress);
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
//------------------------------------------------------------------------------
// Проверяет, закончилась ли фоновая загрузка сцены.
// Нужна, чтобы не убирать экран загрузки, пока модель ПЕ и светофоры
// ещё читаются с диска фоновыми потоками.
//------------------------------------------------------------------------------
bool RouteViewer::isSceneLoadingFinished() noexcept
{
    if (!is_data_ready)
    {
        return false;
    }

    if (!viewer || viewer->recordAndSubmitTasks.empty())
    {
        return false;
    }

    // Сцена считается загруженной, когда модель локомотива перестала грузиться.
    // Критерий — нет живых запросов на чтение файлов моделей. Часть моделей
    // светофоров не компилируется и запрашивается повторно, но такие запросы
    // снимаются сразу и на счётчик не влияют
    auto pager = viewer->recordAndSubmitTasks.front()->databasePager;
    if (!pager)
    {
        return true;
    }

    static int quiet_frames = 0;
    if (pager->numActiveRequests.load() > 0)
    {
        quiet_frames = 0;
        return false;
    }

    // Ещё 1 модель ТУ10 грузится дольше остальных, поэтому ждём паузу
    // в несколько кадров — так счётчик успевает подрасти, если чтение идёт
    return ++quiet_frames > 20;
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void RouteViewer::slotOnCurrentVehicleChanged(int newIndex, int oldIndex)
{
    if (!input_route_handler || !vehicles_handler)
    {
        return;
    }

    VehicleExterior* vehicle = vehicles_handler->getVehicle(newIndex);

    if (!vehicle)
    {
        input_route_handler->clearActiveController();
        LOG_INFO("RouteViewer: No vehicle at index %d", newIndex);        
        return;
    }

    auto cab_idx = vehicle->controlled_cabine_idx;

    LOG_INFO("RouteViewer: Curr. vehicle %d cabine %d IOControllers count: %d", newIndex, cab_idx, vehicle->io_controls.size());

    // Есть ли у ПЕ собственный IOController
    if (!vehicle->io_controls.empty() && vehicle->io_controls[cab_idx])
    {
        // Активируем контроллер в маршрутизаторе
        input_route_handler->setActiveController(vehicle->io_controls[cab_idx]);
        LOG_INFO("RouteViewer: Activated IOController for vehicle %d (index %d)",
                 newIndex, newIndex);
    } else
    {
        // Нет контроллера - используем legacy-режим
        input_route_handler->clearActiveController();
        LOG_INFO("RouteViewer: No IOController for vehicle %d, using legacy mode", newIndex);
    }
}
