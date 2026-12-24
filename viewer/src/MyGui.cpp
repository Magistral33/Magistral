#include "MyGui.h"
#include <cmath>
#include <chrono>
#include <algorithm>
#include <string>
#include <cstdio>       // std::snprintf - значения в «пилюлях» телеметрии
#include <cstring>
#include <map>

#include "filesystem.h"
#include "datetime.h"

#include <QDir>
#include <QCoreApplication>
#include <thread>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include "NewSkybox.h"
// #include "Skybox.h"
#include "Sun.h"
#include "UpdateStatisticsHandler.h"
#include "UpdateControlToServerHandler.h"
#include "VehiclesHandler.h"
#include "UpdateViewerHandler.h"
#include "StationsHandler.h"
#include "TrainLabelsHandler.h"
#include "MouseControlHandler.h"
#include <tcp-client.h>

#include <vsg/io/Options.h>
#include <vsg/maths/common.h>
#include <vsg/maths/vec3.h>
#include <vsg/maths/mat4.h>
#include <vsg/maths/transform.h>
#include <vsg/vk/Context.h>
#include <vsg/vk/CommandBuffer.h>
#include <vsg/app/Viewer.h>
#include <vsg/io/read.h>
#include <vsg/nodes/VertexIndexDraw.h>
#include <vsgImGui/imgui.h>
#include <vsgImGui/Texture.h>

#define STB_IMAGE_IMPLEMENTATION
#include "../../tools/dmd2gltf/include/stb_image.h"

// <vector> и <cstddef> нужны до заголовка vsgImGui: он подключает
// неявно скомпилированный <vector> (precompiled header) без STL-инклюдов,
// после чего std::vector в этом файле не виден.
#include <vector>
#include <cstddef>

#define IMGUI_ENABLE_STD_STRING

//------------------------------------------------------------------------------
// Сигналы модуля ТУ10 (tu10-head), которые читает подсказка курсанта.
// Индексы совпадают с FeedbackSignalId в addons/tu10/tu10-head/include/tu10-head.h.
//------------------------------------------------------------------------------
enum Tu10Signal
{
    TU10_SIG_MAIN_RES     = 5,      // напорная магистраль (ГР), МПа
    TU10_SIG_BRAKE_LINE   = 6,      // тормозная магистраль (ТМ), МПа
    TU10_SIG_DIESEL_RPM   = 4,      // обороты дизеля (нормированные 0..1)
    TU10_SIG_DIRECTION    = 1,      // реверсор: -1, 0, +1
    TU10_SIG_THROTTLE     = 2,      // контроллер КМ: -1 (торможение) ... +1 (тяга)
    TU10_SIG_KRAN395      = 9,      // кран 395: 0..1 (7 положений)
    TU10_SIG_KRAN254      = 10,     // кран 254: 0..1 (ступени)
    TU10_SIG_INSTR_POWER  = 226,    // питание приборов (АБ + приборная панель)
    TU10_SIG_START_READY  = 227,    // пуск дизеля разрешён
    TU10_SIG_STEPS_DONE   = 228,    // битовая маска выполненных этапов
    TU10_SIG_STEP_CUR     = 229,    // номер текущего этапа
    TU10_SIG_STEPS_NUM    = 230,    // количество этапов
    TU10_SIG_CONTROL      = 231,    // тумблер «Управление»
    TU10_SIG_KLUB_POWER   = 232,    // питание КЛУБ-У
    TU10_SIG_EPK_READY    = 233,    // ЭПК включён и взведён (РБ)
    TU10_SIG_DIESEL_RUN   = 234,    // дизель работает
    // TU10_SIG_THROTTLE - положение контроллера машиниста (FS_THROTTLE, 2):
    // -1 (Тормоз 3) ... 0 (нейтраль) ... +1 (Ход 3); ступени ±1/3, ±2/3, ±1.
    TU10_SIG_KLUB_SETUP   = 235,    // настройка КЛУБ-У (резервом) выполнена

};

//------------------------------------------------------------------------------
// Тексты этапов «холодного» запуска (UTF-8), по индексу этапа.
// Порядок совпадает с Tu10Head::buildStartupHint() и Tu10StartupStep.
//------------------------------------------------------------------------------
static const char *TU10_STARTUP_STEPS[] =
{
    "1. Включить АБ «Масса» - Shift+7",
    "2. Включить АВ «ЭСУД» и «Приборная панель» - Shift+1, Shift+2",
    "3. Включить тумблер «Управление» - Shift+3",
    "4. Нажать «Пуск» дизеля - S или Shift+4 (реверсор уже в «0»)",
    "5. Дождаться ХХ, давления масла и ГР ~8 атм",
    "6. Зарядить ТМ краном 395 - T (II), отпустить кран 254 - [ (до 0)",
    "7. Включить КЛУБ-У (O) и ЭПК (F) - только после зарядки ТМ",
    "8. Подтвердить бдительность (РБ) - C или правый Shift",
    "9. Настроить КЛУБ-У: L -> № маш., № поезда, 0 ос., 0 ваг., 0 т -> Enter",
    "10. Реверс: W - вперёд, S - назад (R - по кругу). КМ: A - Ход 1..3, D - сброс/Тормоз 1..3, X - быстрый 0"
};

//------------------------------------------------------------------------------
vsg::ref_ptr<vsg::Data> MyGui::tabletSpriteImage()
{
    static vsg::ref_ptr<vsg::Data> image;
    static bool tried = false;
    if (tried) return image;
    tried = true;
    const QString exe = QCoreApplication::applicationDirPath();
    const QStringList candidates = {
        QDir(exe).filePath("../data/textures/tabl.png"),
        QDir(exe).filePath("data/textures/tabl.png"),
        QString::fromStdString(FileSystem::getInstance().getDataDir()) + QDir::separator() + "textures" + QDir::separator() + "tabl.png",
        QStringLiteral("data/textures/tabl.png"), QStringLiteral("../data/textures/tabl.png")
    };
    for (const QString &candidate : candidates)
    {
        const QByteArray path = QDir::cleanPath(candidate).toLocal8Bit();
        int w=0,h=0,c=0; stbi_uc *pixels=stbi_load(path.constData(), &w, &h, &c, 4);
        if (!pixels) continue;
        auto *rgba = new vsg::ubvec4[static_cast<size_t>(w)*h];
        std::memcpy(rgba,pixels,static_cast<size_t>(w)*h*4); stbi_image_free(pixels);
        image=vsg::ubvec4Array2D::create(static_cast<uint32_t>(w),static_cast<uint32_t>(h),rgba,
                                          vsg::Data::Properties{VK_FORMAT_R8G8B8A8_UNORM});
        qInfo().noquote() << QStringLiteral("Tablet loaded: %1x%2").arg(w).arg(h);
        return image;
    }
    return image;
}

vsg::ref_ptr<vsg::Data> MyGui::tabletLogoImage()
{
    static vsg::ref_ptr<vsg::Data> image;
    static bool tried=false;
    if(tried) return image;
    tried=true;
    const QString exe=QCoreApplication::applicationDirPath();
    const QStringList paths={QDir(exe).filePath("../data/textures/tablet_logo.png"),
        QDir(exe).filePath("data/textures/tablet_logo.png"),
        QString::fromStdString(FileSystem::getInstance().getDataDir())+QDir::separator()+"textures"+QDir::separator()+"tablet_logo.png",
        QStringLiteral("data/textures/tablet_logo.png"),QStringLiteral("../data/textures/tablet_logo.png")};
    for(const QString &candidate:paths){
        const QByteArray path=QDir::cleanPath(candidate).toLocal8Bit(); int w=0,h=0,c=0;
        stbi_uc *pixels=stbi_load(path.constData(),&w,&h,&c,4); if(!pixels) continue;
        auto *rgba=new vsg::ubvec4[static_cast<size_t>(w)*h];
        std::memcpy(rgba,pixels,static_cast<size_t>(w)*h*4); stbi_image_free(pixels);
        image=vsg::ubvec4Array2D::create(static_cast<uint32_t>(w),static_cast<uint32_t>(h),rgba,vsg::Data::Properties{VK_FORMAT_R8G8B8A8_UNORM});
        qInfo().noquote()<<QStringLiteral("Tablet logo loaded: %1x%2").arg(w).arg(h); return image;
    }
    qWarning()<<"Unable to load tablet_logo.png"; return image;
}

vsg::ref_ptr<vsg::Data> MyGui::deviceBadgeIconImage(const char *filename)
{
    static std::map<std::string, vsg::ref_ptr<vsg::Data>> images;
    const auto found = images.find(filename);
    if (found != images.end()) return found->second;

    const QString exe = QCoreApplication::applicationDirPath();
    const QString name = QString::fromUtf8(filename);
    const QStringList paths = {
        QDir(exe).filePath(QStringLiteral("../data/textures/") + name),
        QDir(exe).filePath(QStringLiteral("data/textures/") + name),
        QString::fromStdString(FileSystem::getInstance().getDataDir()) +
            QDir::separator() + QStringLiteral("textures") + QDir::separator() + name,
        QStringLiteral("data/textures/") + name,
        QStringLiteral("../data/textures/") + name
    };
    for (const QString &candidate : paths)
    {
        const QByteArray path = QDir::cleanPath(candidate).toLocal8Bit();
        int width = 0, height = 0, channels = 0;
        stbi_uc *pixels = stbi_load(path.constData(), &width, &height, &channels, 4);
        if (!pixels) continue;
        auto *rgba = new vsg::ubvec4[static_cast<size_t>(width) * height];
        std::memcpy(rgba, pixels, static_cast<size_t>(width) * height * 4);
        stbi_image_free(pixels);
        auto image = vsg::ubvec4Array2D::create(
            static_cast<uint32_t>(width), static_cast<uint32_t>(height), rgba,
            vsg::Data::Properties{VK_FORMAT_R8G8B8A8_UNORM});
        images.emplace(filename, image);
        return image;
    }
    qWarning() << "Unable to load device badge icon" << filename;
    images.emplace(filename, vsg::ref_ptr<vsg::Data>{});
    return {};
}

//------------------------------------------------------------------------------
// Палитра карточек HUD в стиле лаунчера MAGISTRAL (deploy\themes\rrs-modern.qss):
// bg #0E1014, surface #15181E, text #E6E9EF, dim #98A2B3, accent #E2231A.
//------------------------------------------------------------------------------
const ImVec4 MyGui::_hud_card_bg     = ImVec4(0.09f, 0.10f, 0.12f, 0.88f);
const ImVec4 MyGui::_hud_card_border = ImVec4(1.0f, 1.0f, 1.0f, 0.12f);
const ImVec4 MyGui::_hud_accent      = ImVec4(0.886f, 0.137f, 0.102f, 1.0f);   // #E2231A
const ImVec4 MyGui::_hud_done        = ImVec4(0.478f, 0.741f, 0.545f, 1.0f);   // приглушённый зелёный
const ImVec4 MyGui::_hud_text        = ImVec4(0.902f, 0.914f, 0.937f, 1.0f);   // #E6E9EF
const ImVec4 MyGui::_hud_dim         = ImVec4(0.596f, 0.635f, 0.702f, 1.0f);   // #98A2B3
const ImVec4 MyGui::_hud_pill_bg     = ImVec4(1.0f, 1.0f, 1.0f, 0.07f);

//------------------------------------------------------------------------------
// Начало карточки HUD: графитовый фон, тонкая обводка, скругление 10 px,
// без стандартной шапки ImGui, увеличенные отступы (14/12) и зазоры (8/6).
//------------------------------------------------------------------------------
bool MyGui::beginHudCard(const char *id, const ImGuiWindowFlags flags) const
{
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(14.0f, 12.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(8.0f, 6.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, _hud_radius);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, _hud_radius * 0.5f);
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, _hud_radius * 0.8f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemInnerSpacing, ImVec2(6.0f, 4.0f));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, _hud_card_bg);
    ImGui::PushStyleColor(ImGuiCol_Border, _hud_card_border);
    ImGui::PushStyleColor(ImGuiCol_TitleBg, _hud_card_bg);
    ImGui::PushStyleColor(ImGuiCol_TitleBgActive, _hud_card_bg);
    ImGui::PushStyleColor(ImGuiCol_TitleBgCollapsed, _hud_card_bg);
    ImGui::PushStyleColor(ImGuiCol_Text, _hud_text);

    return ImGui::Begin(id, nullptr, flags);
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MyGui::endHudCard() const
{
    ImGui::End();
    ImGui::PopStyleColor(6);
    ImGui::PopStyleVar(7);
}

//------------------------------------------------------------------------------
// Бейдж горячей клавиши: [ Shift+7 ] - тёмная «пилюля» со скруглением,
// контрастный светлый текст и тонкая обводка.
//------------------------------------------------------------------------------
void MyGui::hotkeyBadge(const char *key) const
{
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, _hud_radius * 0.6f);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(7.0f, 2.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
    ImGui::PushStyleColor(ImGuiCol_Button, _hud_pill_bg);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, _hud_pill_bg);
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, _hud_pill_bg);
    ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(1.0f, 1.0f, 1.0f, 0.22f));
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 1.0f, 1.0f, 0.95f));

    ImGui::Button(key);

    ImGui::PopStyleColor(5);
    ImGui::PopStyleVar(3);
}

//------------------------------------------------------------------------------
// Сигналы текущей ПЕ и признак «это ТУ10 с сигналами запуска».
// Читаются один раз за кадр в record(), остальные функции берут значения
// через startupSignal().
//------------------------------------------------------------------------------
void MyGui::updateStartupSignals() const
{
    _startup_signals.clear();
    _is_startup_vehicle = false;

    if (!params->vehicles_handler)
    {
        return;
    }

    try
    {
        _startup_signals = params->vehicles_handler->getCurrentVehicleSignals();
    }
    catch (const std::exception &)
    {
        _startup_signals.clear();   // данных ПЕ нет - рация не рисуется
    }

    // Модуль ТУ10 пишет номер этапа и количество этапов в 229 и 230.
    _is_startup_vehicle = (_startup_signals.size() > static_cast<size_t>(TU10_SIG_STEPS_NUM)) &&
                          (startupSignal(TU10_SIG_STEPS_NUM) > 0.5f);
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
float MyGui::startupSignal(int id) const
{
    if (id < 0 || static_cast<size_t>(id) >= _startup_signals.size())
    {
        return 0.0f;
    }
    return _startup_signals[static_cast<size_t>(id)];
}

void MyGui::updateDeviceAnimations(const double now_sec) const
{
    if (device_animation_time < 0.0)
    {
        device_animation_time = now_sec;
        tablet_anim_t = params->is_show_tablet ? 1.0f : 0.0f;
        tablet_anim_target = params->is_show_tablet;
        return;
    }

    const float dt = static_cast<float>(std::clamp(now_sec - device_animation_time, 0.0, 0.1));
    device_animation_time = now_sec;

    const auto advance = [dt](float &value, const bool target, const float open_time,
                              const float close_time)
    {
        const float duration = target ? open_time : close_time;
        const float step = duration > 0.0f ? dt / duration : 1.0f;
        value = std::clamp(value + (target ? step : -step), 0.0f, 1.0f);
    };
    advance(tablet_anim_t, tablet_anim_target, 0.28f, 0.22f);
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
MyGui::MyGui(vsg::ref_ptr<GUIParams> in_params, [[maybe_unused]] vsg::ref_ptr<vsg::Options> options)
    : params(in_params)
{
    // Планшет скрыт до вызова клавишей Tab.
    params->is_show_tablet = false;
    params->tablet_minimized = true;
    tablet_anim_target = false;
    tablet_anim_t = 0.0f;
    params->tablet_power_state = 0; // OFF

    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();

    FileSystem &fs = FileSystem::getInstance();

    std::string font_path = fs.getFontsDir() + fs.separator() + "JetBrainsMono-Regular.ttf";

    io.Fonts->AddFontFromFileTTF(font_path.c_str(),
                                 font_size,
                                 NULL,
                                 io.Fonts->GetGlyphRangesCyrillic());

    //io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;

    _trains_list_params.vehicles_handler = params->vehicles_handler;
    _trains_list_params.viewer_handler = params->viewer_handler;
    _trains_list_params.tcp_client = params->tcp_client;
    _trains_list_params.hud_background = params->hud_background;
    _trains_list_params.hud_text = params->hud_text;
    _trains_list_params.hud_current_train = params->hud_current_train;
    _trains_list_params.hud_controlled_train = params->hud_controlled_train;
    _trains_list_widget = new TrainsListWidget(&_trains_list_params);

    _train_profile_params.vehicles_handler = params->vehicles_handler;
    _train_profile_params.traffic_lights_handler = params->traffic_lights_handler;
    _train_profile_params.backward_m = static_cast<float>(params->train_profile_backward);
    _train_profile_params.forward_m = static_cast<float>(params->train_profile_forward);
    _train_profile_params.hud_background = params->hud_background;
    _train_profile_params.hud_train_profile_grid = params->hud_train_profile_grid;
    _train_profile_params.hud_train_profile_grid_label = params->hud_train_profile_grid_label;
    _train_profile_params.hud_train_profile_baseline = params->hud_train_profile_baseline;
    _train_profile_params.hud_train_profile_curve = params->hud_train_profile_curve;
    _train_profile_params.hud_train_profile_uncontrolled = params->hud_train_profile_uncontrolled;
    _train_profile_params.hud_train_profile_current = params->hud_train_profile_current;
    _train_profile_params.hud_train_profile_controlled = params->hud_train_profile_controlled;
    _train_profile_params.hud_train_profile_station_text = params->hud_train_profile_station_text;
    _train_profile_params.hud_train_profile_signal_body = params->hud_train_profile_signal_body;
    _train_profile_params.hud_train_profile_signal_letter = params->hud_train_profile_signal_letter;
    _train_profile_params.hud_train_profile_speed_limit_border = params->hud_train_profile_speed_limit_border;
    _train_profile_params.hud_train_profile_speed_limit_fill = params->hud_train_profile_speed_limit_fill;
    _train_profile_params.hud_train_profile_speed_limit_text = params->hud_train_profile_speed_limit_text;
    _train_profile_params.hud_train_profile_speed_limit_bg = params->hud_train_profile_speed_limit_bg;
    _train_profile_widget = new TrainProfileHintWidget(&_train_profile_params);
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MyGui::compile(vsg::Context& context)
{
    if (_tablet_texture)
    {
        _tablet_texture->compile(context);
        _tablet_texture_device = context.deviceID;
    }
    if (_tablet_logo_texture)
    {
        _tablet_logo_texture->compile(context);
        _tablet_logo_texture_device = context.deviceID;
    }
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MyGui::record(vsg::CommandBuffer& cb) const
{
    bool is_modified_key = ImGui::IsKeyPressed(ImGuiKey_LeftShift) ||
                           ImGui::IsKeyPressed(ImGuiKey_RightShift) ||
                           ImGui::IsKeyPressed(ImGuiKey_LeftCtrl) ||
                           ImGui::IsKeyPressed(ImGuiKey_RightCtrl) ||
                           ImGui::IsKeyPressed(ImGuiKey_LeftAlt) ||
                           ImGui::IsKeyPressed(ImGuiKey_RightAlt);

    // Рисуем последним в record(), чтобы экран закрывал весь HUD, включая
    // значки свёрнутых устройств и любые окна, показанные в этом кадре.
    if (params->session_loading)
    {
        showSessionLoadingScreen(cb.deviceID);
        return;
    }

    // Загрузка: пока симулятор не прислал всё необходимое, окно не должно
    // оставаться белым или пустым — показываем приветствие и этап загрузки
    if (params->loading_screen)
    {
        showLoadingScreen();
    }

    // Статус вьювера
    if (!params->status.isEmpty())
    {
        showStatus();
    }

    // Подтверждение выхода по Esc
    if (ImGui::IsKeyPressed(ImGuiKey_Escape) && !params->prev_Esc)
    {
        params->is_show_quit_dialog = !params->is_show_quit_dialog;
    }
    params->prev_Esc = ImGui::IsKeyPressed(ImGuiKey_Escape);

    if (params->is_show_quit_dialog)
    {
        showQuitDialog();
    }

    // Отображение статистики
    if (ImGui::IsKeyPressed(ImGuiKey_F11) && !params->prev_F11 && !is_modified_key)
    {
        params->is_show_statistics = !params->is_show_statistics;
    }
    params->prev_F11 = ImGui::IsKeyPressed(ImGuiKey_F11);

    if (params->is_show_statistics)
    {
        showStatistics();
    }

    // Отображение настроек
    if (ImGui::IsKeyPressed(ImGuiKey_F10) && !params->prev_F10 && !is_modified_key)
    {
        params->is_show_settings = !params->is_show_settings;
    }
    params->prev_F10 = ImGui::IsKeyPressed(ImGuiKey_F10);

    if (params->is_show_settings)
    {
        showSettings();
    }

    // Отображение диалога переименования поезда
    if (ImGui::IsKeyPressed(ImGuiKey_F8) && !params->prev_F8 && !is_modified_key)
    {
        params->is_show_trane_rename_dialog = !params->is_show_trane_rename_dialog;
    }
    params->prev_F8 = ImGui::IsKeyPressed(ImGuiKey_F8);

    if (params->is_show_trane_rename_dialog)
    {
        showTrainRenameDialog();
    }

    // Отображение HUD
    if (ImGui::IsKeyPressed(ImGuiKey_F7) && !params->prev_F7 && !is_modified_key)
    {
        params->is_show_HUD = !params->is_show_HUD;

        // При глобальном скрытии HUD прячем подписи станций вне зависимости
        // от состояния кнопки; при показе возвращаем согласно кнопке
        if (params->stations_handler)
        {
            params->stations_handler->setVisible(
                params->is_show_HUD && params->hud_show_stations);
        }
        if (params->train_labels_handler)
        {
            params->train_labels_handler->setVisible(
                params->is_show_HUD && params->hud_show_train_labels);
        }
    }
    params->prev_F7 = ImGui::IsKeyPressed(ImGuiKey_F7);

    if (params->is_show_HUD)
    {
        showHUD();
    }

    // Камера/управление из кабины: F1/F2 или Enter (взятие управления ПЕ).
    // Флаг нужен, чтобы HUD запуска не появлялся на общих видах маршрута.
    if (params->viewer_handler)
    {
        params->is_in_cabina = params->viewer_handler->isCabineView();
    }

    // HUD «холодного» запуска ТУ10 (нижняя строка статуса и окно подсказки)
    // показывается только после полного завершения загрузки маршрута/сценария
    // и перехода в кабину: во время экрана «Добро пожаловать в сценарий ...»
    // его не рисуем, чтобы он не накладывался на загрузочный экран.
    updateStartupSignals();
    const bool startup_hud_ready =
        !params->loading_screen && params->is_in_cabina && _is_startup_vehicle;

    // Подсказка курсанта: H или F1. Дублирует кнопку в 3D-кабине (если она
    // есть в модели) и работает из любой кабины.
    {
        const bool cur_H = ImGui::IsKeyPressed(ImGuiKey_H);
        if (cur_H && !params->prev_Hint && !is_modified_key)
        {
            params->is_show_startup_hint = !params->is_show_startup_hint;
        }
        params->prev_Hint = cur_H;

        const bool cur_F1 = ImGui::IsKeyPressed(ImGuiKey_F1);
        if (cur_F1 && !params->prev_F1_hint)
        {
            params->is_show_startup_hint = !params->is_show_startup_hint;
        }
        params->prev_F1_hint = cur_F1;
    }

    updateDeviceAnimations(std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count());
    if (startup_hud_ready)
    {
        const bool tab_down = ImGui::IsKeyDown(ImGuiKey_Tab);
        if (ImGui::IsKeyPressed(ImGuiKey_Tab) && !params->prev_Tab_tablet)
        {
            tablet_anim_target = !tablet_anim_target;
            params->tablet_minimized = !tablet_anim_target;
            params->is_show_tablet = tablet_anim_target;
            if (params->is_show_tablet && params->tablet_power_state == 0)
            {
                params->tablet_power_state = 1;
                params->tablet_boot_started = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
            }
        }
        params->prev_Tab_tablet = tab_down;
        if (tablet_anim_t <= 0.0f) showTabletBadge(cb.deviceID);
        if (tablet_anim_target || tablet_anim_t > 0.0f) showServiceTablet(cb.deviceID);
    }

    if (params->vehicles_handler)
    {
        params->speed_factor = params->vehicles_handler->getSpeedFactor();
        params->sim_time = params->vehicles_handler->getDateTime();
        if (params->sim_time && params->use_server_time)
        {
            params->year = params->sim_time->date.year();
            params->month = params->sim_time->date.month();
            params->day = params->sim_time->date.day();
            params->hour = params->sim_time->time.hour();
            params->minute = params->sim_time->time.minute();
            params->sec = params->sim_time->time.sec();
            params->msec = params->sim_time->time.msec();
        }
        else
        {
            check_date_time();
        }

        // Отображение дебаг-строки подвижного состава
        if (ImGui::IsKeyPressed(ImGuiKey_F9) && !params->prev_F9)
        {
            params->is_show_debug_msg = !params->is_show_debug_msg;
            params->controls_handler->setNeedDebugMsg(params->is_show_debug_msg);
        }
        params->prev_F9 = ImGui::IsKeyPressed(ImGuiKey_F9);

        // Строка нажмите Enter для управления
        if (params->vehicles_handler)
        {
            params->is_no_controlled =
                            (params->vehicles_handler->getCurrentVehicleIndex() !=
                            params->vehicles_handler->getControlledVehicleIndex());

            VehicleExterior* cur_vehicle = params->vehicles_handler->getCurrentVehicle();
            params->is_no_cabine_control = ((cur_vehicle != nullptr) &&
                                            (cur_vehicle->controlled_cabine_idx != cur_vehicle->current_cabine_idx));
        }
    }
    else
    {
        params->prev_F9 = false;
        params->is_show_debug_msg = false;
        params->is_no_controlled = false;

        check_date_time();
    }

    simulator_time_t datetime({static_cast<int16_t>(params->year), static_cast<uint8_t>(params->month), static_cast<uint8_t>(params->day)},
                              {static_cast<uint8_t>(params->hour), static_cast<uint8_t>(params->minute), static_cast<uint8_t>(params->sec), static_cast<uint8_t>(params->msec)});

    if (params->sun)
    {
        params->sun->update(datetime, 3.0, params->latitude, params->longitude);
    }

    if (params->new_skybox)
    {
        params->new_skybox->set_date_time(datetime);
        if (params->sun)
        {
            params->new_skybox->set_sun_direction(params->sun->azimuth_deg,
                                                  params->sun->altitude_deg);
        }
    }

    if (params->is_show_debug_msg)
    {
        showDebugMsg();
    }

    if (params->is_no_controlled)
    {
        showNoControlled();
    }

    if (params->is_no_cabine_control)
    {
        showNoCabineControl();
    }

    if (params->speed_factor == 0)
    {
        showPauseState();
    }

    showControlTooltip();
}

void MyGui::showSessionLoadingScreen(const uint32_t device_id) const
{
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    if (display.x < 1.0f || display.y < 1.0f) return;

    const double now = std::chrono::duration<double>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
    if (params->session_loading_started_at_sec < 0.0)
        params->session_loading_started_at_sec = now;

    const double elapsed = now - params->session_loading_started_at_sec;
    // loading_screen снимается только после фактической подготовки сцены.
    // Дополнительно выдерживаем минимум 2 секунды от запуска viewer.
    if (!params->loading_screen &&
        params->session_loading_complete_started_at_sec < 0.0 && elapsed >= 2.0)
        params->session_loading_complete_started_at_sec = now;

    // После полного заполнения полосы держим 100% ещё 0.15 секунды.
    if (params->session_loading_complete_started_at_sec >= 0.0 &&
        params->session_loading_fade_started_at_sec < 0.0 &&
        now - params->session_loading_complete_started_at_sec >= 0.35 + 0.15)
        params->session_loading_fade_started_at_sec = now;

    float alpha = 1.0f;
    if (params->session_loading_fade_started_at_sec >= 0.0)
    {
        alpha = 1.0f - static_cast<float>(std::clamp(
            (now - params->session_loading_fade_started_at_sec) / 0.40, 0.0, 1.0));
        if (alpha <= 0.0f)
        {
            params->session_loading = false;
            return;
        }
    }

    vsg::ref_ptr<vsg::Viewer> viewer = params->viewer;
    if (!_tablet_logo_texture)
        if (auto logo = tabletLogoImage()) _tablet_logo_texture = vsgImGui::Texture::create(logo);
    if (_tablet_logo_texture && _tablet_logo_texture_device != device_id && viewer && viewer->compileManager)
        if (viewer->compileManager->compile(_tablet_logo_texture)) _tablet_logo_texture_device = device_id;

    ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f), ImGuiCond_Always);
    ImGui::SetNextWindowSize(display, ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, alpha);
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration |
        ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoBackground;
    ImGui::Begin("##session_loading", nullptr, flags);
    ImDrawList *dl = ImGui::GetForegroundDrawList();
    const ImVec2 center(display.x * 0.5f, display.y * 0.5f);
    const int overlay_alpha = static_cast<int>(alpha * 255.0f + 0.5f);
    dl->AddRectFilled(ImVec2(-2.0f, -2.0f),
                      ImVec2(display.x + 2.0f, display.y + 2.0f),
                      IM_COL32(17, 20, 26, overlay_alpha));

    float progress = static_cast<float>(std::min(elapsed / 4.0, 0.85));
    if (params->session_loading_complete_started_at_sec >= 0.0)
    {
        const double completion_elapsed = now - params->session_loading_complete_started_at_sec;
        progress = 0.85f + 0.15f * static_cast<float>(std::clamp(
            completion_elapsed / 0.35, 0.0, 1.0));
    }
    const char *status = progress < 0.35f
        ? u8"Инициализация участка и контактной сети..."
        : progress < 0.70f
            ? u8"Загрузка тепловоза ТУ10М-001 и приборов КЛУБ-У..."
            : u8"Подключение радиостанции ДСП и терминала машиниста...";
    const float logo_w = std::clamp(display.x * 0.30f, 360.0f, 420.0f);
    float logo_h = 100.0f;
    const bool logo_ready = _tablet_logo_texture &&
        _tablet_logo_texture->id(device_id) != ImTextureID{};
    if (logo_ready)
        logo_h = logo_w / std::max(0.1f, static_cast<float>(_tablet_logo_texture->width) /
                                           static_cast<float>(_tablet_logo_texture->height));
    const float content_h = logo_h + 18.0f + 6.0f + 18.0f;
    const float top = center.y - content_h * 0.5f;
    if (logo_ready)
    {
        const ImVec2 lo(center.x - logo_w * 0.5f, top);
        dl->AddImage(ImTextureRef(_tablet_logo_texture->id(device_id)), lo,
                     ImVec2(lo.x + logo_w, lo.y + logo_h), ImVec2(0, 0), ImVec2(1, 1),
                     IM_COL32(255, 255, 255, overlay_alpha));
    }
    const ImVec2 bar(center.x - logo_w * 0.5f, top + logo_h + 18.0f);
    dl->AddRectFilled(bar, ImVec2(bar.x + logo_w, bar.y + 6.0f), IM_COL32(28, 33, 43, overlay_alpha), 3.0f);
    if (progress > 0.0f)
        dl->AddRectFilled(bar, ImVec2(bar.x + logo_w * progress, bar.y + 6.0f),
                          IM_COL32(226, 35, 26, overlay_alpha), 3.0f);
    const ImVec2 text_size = ImGui::CalcTextSize(status);
    dl->AddText(ImVec2(center.x - text_size.x * 0.5f, bar.y + 18.0f),
                IM_COL32(148, 163, 184, overlay_alpha), status);
    ImGui::End();
    ImGui::PopStyleVar(3);
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MyGui::showLoadingScreen() const
{
    ImGuiIO &io = ImGui::GetIO();
    const ImVec2 display = io.DisplaySize;

    // Размер окна ещё неизвестен — значит, первый кадр. Экран загрузки
    // начнёт рисоваться со следующего кадра, автоматически
    if (display.x < 1.0f || display.y < 1.0f)
    {
        return;
    }

    // Задержка в пару кадров: окно загрузки подаём не с самого первого кадра,
    // а когда окно уже успело показаться. Так надёжнее попасть на экран
    static int shown_frames = 0;
    if (++shown_frames < 3)
    {
        return;
    }

    // Закрашиваем всё окно тёмным фоном. Текст рисуем внутри этого же окна:
    // ImGui обрезает всё, что выходит за его пределы, по окну
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.0f, 0.0f, 0.0f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::SetNextWindowFocus();
    ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
    ImGui::SetNextWindowSize(display);

    // Фон должен перекрывать всё, включая окна интерфейса позади
    ImGui::GetBackgroundDrawList()->AddRectFilled(
        ImVec2(0.0f, 0.0f), display, IM_COL32(0, 0, 0, 255));

    ImGuiWindowFlags flags = 0;
    flags |= ImGuiWindowFlags_NoTitleBar;
    flags |= ImGuiWindowFlags_NoResize;
    flags |= ImGuiWindowFlags_NoMove;
    flags |= ImGuiWindowFlags_NoCollapse;
    flags |= ImGuiWindowFlags_NoScrollbar;
    flags |= ImGuiWindowFlags_NoBringToFrontOnFocus;
    flags |= ImGuiWindowFlags_NoNav;
    flags |= ImGuiWindowFlags_NoInputs;
    flags |= ImGuiWindowFlags_NoBackground;

    bool open = true;
    ImGui::Begin("##loading_bg", &open, flags);

    const float width = ImGui::GetWindowWidth();
    const float height = ImGui::GetWindowHeight();
    ImDrawList *draw_list = ImGui::GetWindowDrawList();
    const ImVec2 origin = ImGui::GetWindowPos();

    const char *welcome = u8"Добро пожаловать в сценарий";
    const ImVec2 welcome_size = ImGui::CalcTextSize(welcome);

    // Название текущего сценария; если сценарий неизвестен — запасной вариант
    const std::string scenario_title =
        params->scenario_name.isEmpty() ? std::string(u8"МАГИСТРАЛЬ")
                                        : params->scenario_name.toStdString();
    const char *title = scenario_title.c_str();
    const ImVec2 title_size = ImGui::CalcTextSize(title);

    // Этап загрузки: текст постоянный, служебные сообщения модулей
    // в этот экран не попадают
    std::string status = u8"идёт загрузка сценария";
    const int dots = static_cast<int>(ImGui::GetTime() * 2.0);
    for (int i = 0; i < 3; ++i)
    {
        status += (i < dots % 4) ? "." : " ";
    }
    const ImVec2 status_size = ImGui::CalcTextSize(status.c_str());

    const float welcome_scale = 1.9f;
    const float title_scale = 2.6f;
    const float line_welcome = welcome_size.y * welcome_scale;
    const float line_title = title_size.y * title_scale;

    const float top = height * 0.38f;
    draw_list->AddText(ImGui::GetFont(), welcome_size.y * welcome_scale,
                       ImVec2(origin.x + (width - welcome_size.x * welcome_scale) * 0.5f, origin.y + top),
                       IM_COL32(220, 205, 205, 255), welcome);
    draw_list->AddText(ImGui::GetFont(), title_size.y * title_scale,
                       ImVec2(origin.x + (width - title_size.x * title_scale) * 0.5f,
                              origin.y + top + line_welcome + 10.0f),
                       IM_COL32(235, 30, 35, 255), title);
    // --- Black-red accent: red progress bar filling linearly over 10 seconds ---
    const float bar_h = 6.0f;
    const float bar_margin = width * 0.18f;
    const float bar_y = origin.y + height - 60.0f;

    // Текст статуса размещаем прямо над нижней полоской прогресса
    draw_list->AddText(ImGui::GetFont(), status_size.y,
                       ImVec2(origin.x + (width - status_size.x) * 0.5f,
                              bar_y - status_size.y - 12.0f),
                       IM_COL32(150, 60, 60, 255), status.c_str());

    draw_list->AddRectFilled(
        ImVec2(origin.x + bar_margin, bar_y),
        ImVec2(origin.x + width - bar_margin, bar_y + bar_h),
        IM_COL32(40, 10, 10, 255));

    // Полоса прогресса равномерно заполняется от 0% до 100% строго за 10.0 секунд
    // от момента старта загрузки (loading_started_at_sec), без пульсации.
    const double now_sec = std::chrono::duration_cast<std::chrono::duration<double>>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
    const double elapsed_sec =
        (params->loading_started_at_sec >= 0.0) ? (now_sec - params->loading_started_at_sec) : 0.0;
    const float progress = static_cast<float>(std::min<double>(elapsed_sec / 10.0, 1.0));
    const float fill = (width - 2.0f * bar_margin) * progress;
    draw_list->AddRectFilled(
        ImVec2(origin.x + bar_margin, bar_y),
        ImVec2(origin.x + bar_margin + fill, bar_y + bar_h),
        IM_COL32(235, 30, 35, 255));

    ImGui::End();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(2);
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MyGui::showStatus() const
{
    int w = 400;
    int h = 150;

    ImGui::SetNextWindowSize(ImVec2(w, h));

    ImGuiIO &io = ImGui::GetIO();

    ImVec2 content_size = io.DisplaySize;

    ImGui::SetNextWindowPos(ImVec2( (content_size.x - w) / 2, (content_size.y - h) / 2));

    ImGuiWindowFlags window_flags = 0;
    window_flags |= ImGuiWindowFlags_NoResize;
    window_flags |= ImGuiWindowFlags_NoCollapse;
    window_flags |= ImGuiWindowFlags_NoInputs;

    bool open_ptr = true;

    ImGui::PushStyleColor(ImGuiCol_WindowBg, params->hud_background);
    ImGui::Begin(u8"Загрузка... Пожалуйста, подождите...", &open_ptr, window_flags);
    ImGui::PopStyleColor();
    ImGui::Text(u8"%s", params->status.toStdString().c_str());
    ImGui::End();
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MyGui::showQuitDialog() const
{
    int w = 400;
    int h = 150;

    int cx = w / 2;
    int cy = h / 2;

    ImGui::SetNextWindowSize(ImVec2(w, h));

    ImGuiIO &io = ImGui::GetIO();

    ImVec2 content_size = io.DisplaySize;

    ImGui::SetNextWindowPos(ImVec2( (content_size.x - w) / 2, (content_size.y - h) / 2));

    ImGuiWindowFlags window_flags = 0;
    window_flags |= ImGuiWindowFlags_NoResize;
    window_flags |= ImGuiWindowFlags_NoCollapse;

    bool open_ptr = true;

    ImGui::Begin(u8"Вы действительно хотите выйти?", &open_ptr, window_flags);

    int bw = w / 4;
    int bh = h / 4;

    ImGui::SetCursorPos(ImVec2(static_cast<int>(cx - 3 * bw / 2), static_cast<int>(cy - bh / 2)));
    if (ImGui::Button(u8"Да", ImVec2(bw, bh)))
    {
        ImGui::SetCursorPos(ImVec2(cx, cy));
        vsg::ref_ptr<vsg::Viewer> viewer = params->viewer;
        if (viewer)
            viewer->close();
    }

    ImGui::SetCursorPos(ImVec2(static_cast<int>(cx + bw / 2), static_cast<int>(cy - bh / 2)));
    if (ImGui::Button(u8"Нет", ImVec2(bw, bh)))
    {
        ImGui::SetCursorPos(ImVec2(cx, cy));
        params->is_show_quit_dialog = false;
    }

    ImGui::End();
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MyGui::showStatistics() const
{
    QString text = QString("Device: %1 ").arg(params->physicalDeviceName);
    text += QString("FPS:%1 (lowest:%2)")
                    .arg(params->statistics_handler->getAverageFPS(), 6, 'f', 1)
                    .arg(params->statistics_handler->getLowestFPS(), 6, 'f', 1);

    ImVec2 text_size = ImGui::CalcTextSize(text.toStdString().c_str());

    ImGuiIO &io = ImGui::GetIO();
    ImVec2 content_size = io.DisplaySize;

    ImGui::SetNextWindowPos(ImVec2(content_size.x - text_size.x - 20, 0));
    ImGui::SetNextWindowSize(ImVec2(text_size.x + 20, text_size.y + 20));

    ImGuiWindowFlags window_flags = 0;
    window_flags |= ImGuiWindowFlags_NoTitleBar;
    window_flags |= ImGuiWindowFlags_NoResize;
    window_flags |= ImGuiWindowFlags_NoCollapse;
    window_flags |= ImGuiWindowFlags_NoInputs;

    bool open_ptr = true;

    ImGui::PushStyleColor(ImGuiCol_WindowBg, params->hud_background);
    ImGui::Begin(u8"Статистика", &open_ptr, window_flags);
    ImGui::PopStyleColor();
    ImGui::PushStyleColor(ImGuiCol_Text, params->hud_text);
    ImGui::Text(u8"%s", text.toStdString().c_str());
    ImGui::PopStyleColor();
    ImGui::End();
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MyGui::showSettings() const
{
    // Окно настроек света по умолчанию закрыто (открывается/скрывается F10).
    // Крестик окна гасит тот же флаг, что и клавиша, чтобы окно не висело
    // поверх кабины и не перекрывало карточку подготовки курсанта.
    if (!ImGui::Begin("Light settings", &params->is_show_settings))
    {
        ImGui::End();
        return;
    }

    if (params->sim_time)
    {
        ImGui::RadioButton("Время сервера: ", &(params->use_server_time), 1);
        ImGui::SameLine();
        std::string text_server_datetime = params->sim_time->getString(false).toStdString();
        ImGui::Text(u8"%s", text_server_datetime.c_str());
    }
    else
    {
        ImGui::RadioButton("Время сервера: недоступно", false);
    }

    ImGui::RadioButton("Задать время вручную:", &(params->use_server_time), 0);

    ImGuiInputTextFlags flags = params->use_server_time ? ImGuiInputTextFlags_ReadOnly : 0;
    ImGui::PushItemWidth((ImGui::CalcItemWidth() - 2 * ImGui::GetStyle().ItemSpacing.x) / 3);
    constexpr int16_t one = 1;

    ImGui::InputScalar("year", ImGuiDataType_S16, &params->year, &one, NULL, NULL, flags);
    ImGui::SameLine();
    ImGui::InputScalar("month ", ImGuiDataType_S16, &params->month, &one, NULL, NULL, flags);
    ImGui::SameLine();
    ImGui::InputScalar("day", ImGuiDataType_S16, &params->day, &one, NULL, NULL, flags);

    ImGui::InputScalar("hour", ImGuiDataType_S16, &params->hour, &one, NULL, NULL, flags);
    ImGui::SameLine();
    ImGui::InputScalar("minute", ImGuiDataType_S16, &params->minute, &one, NULL, NULL, flags);
    ImGui::SameLine();
    ImGui::InputScalar("sec", ImGuiDataType_S16, &params->sec, &one, NULL, NULL, flags);

    ImGui::PopItemWidth();

    static int day_seconds;
    day_seconds = params->hour * 3600 + params->minute * 60 + params->sec;
    if (ImGui::SliderInt("Day seconds", &day_seconds, 0, 86399))
    {
        params->hour = day_seconds / 3600;
        params->minute = (day_seconds - params->hour * 3600) / 60;
        params->sec = day_seconds % 60;
    }

    if (ImGui::CollapsingHeader("Sun parameters"))
    {
        ImGui::ColorEdit3("Ambient color", params->sun->ambient->color.data());
        ImGui::Checkbox("Set ambient intensity manually", &(params->sun->use_gui_ambient_intensity));
        if (params->sun->use_gui_ambient_intensity)
        {
            ImGui::SliderFloat("Ambient intensity", &(params->sun->ambient->intensity), 0.0f, 1.0f, "%.3f");
        }
        else
        {
            ImGui::Text("Ambient intensity: %.3f", params->sun->ambient->intensity);
        }

        ImGui::ColorEdit3("color", params->sun->sun->color.data());
        ImGui::Checkbox("Set sun intensity manually", &(params->sun->use_gui_sun_intensity));
        if (params->sun->use_gui_sun_intensity)
        {
            ImGui::SliderFloat("Sun intensity", &(params->sun->sun->intensity), 0.0f, 10.0f, "%.3f");
        }
        else
        {
            ImGui::Text("Sun intensity: %.3f", params->sun->sun->intensity);
        }

        ImGui::Checkbox("Set sun direction manually", &(params->sun->use_gui_sun_direction));
        if (params->sun->use_gui_sun_direction)
        {
            ImGui::SliderFloat("Sun azimuth", &(params->sun->azimuth_deg), 0.0f, 360.0f, "%.3f");
            ImGui::SliderFloat("Sun altitude", &(params->sun->altitude_deg), -90.0f, 90.0f, "%.3f");
        }
        else
        {
            ImGui::Text("Sun azimuth: %.3f", params->sun->azimuth_deg);
            ImGui::Text("Sun altitude: %.3f", params->sun->altitude_deg);
        }
    }

    ImGui::End();
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MyGui::showDebugMsg() const
{
    QString debugMsg = params->vehicles_handler->getDebugMessage();
    QStringList lines = debugMsg.split('\n');
    float h = font_size * (lines.count() + 1);

    ImGuiIO &io = ImGui::GetIO();
    ImVec2 content_size = io.DisplaySize;

    ImGui::SetNextWindowSize(ImVec2(content_size.x, h));
    ImGui::SetNextWindowPos(ImVec2(0, content_size.y - h));

    ImGuiWindowFlags window_flags = 0;
    window_flags |= ImGuiWindowFlags_NoTitleBar;
    window_flags |= ImGuiWindowFlags_NoResize;
    window_flags |= ImGuiWindowFlags_NoCollapse;
    window_flags |= ImGuiWindowFlags_NoInputs;

    bool open_ptr = true;

    ImGui::PushStyleColor(ImGuiCol_WindowBg, params->hud_background);
    ImGui::Begin(u8"Консоль отладки", &open_ptr, window_flags);
    ImGui::PopStyleColor();
    ImGui::Text(u8"%s", debugMsg.toStdString().c_str());
    ImGui::End();
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MyGui::showNoControlled() const
{
    const char *text = "Нажмите Enter для управления данной ПЕ";
    ImVec2 text_size = ImGui::CalcTextSize(text);

    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(ImVec2(text_size.x + 20, text_size.y + 20));

    ImGuiWindowFlags window_flags = 0;
    window_flags |= ImGuiWindowFlags_NoTitleBar;
    window_flags |= ImGuiWindowFlags_NoResize;
    window_flags |= ImGuiWindowFlags_NoCollapse;
    window_flags |= ImGuiWindowFlags_NoInputs;

    bool open_ptr = true;

    ImGui::PushStyleColor(ImGuiCol_WindowBg, params->hud_background);
    ImGui::Begin(u8"Состояние управления ПЕ", &open_ptr, window_flags);
    ImGui::PopStyleColor();
    ImGui::PushStyleColor(ImGuiCol_Text, params->hud_warning_text);
    ImGui::Text(u8"%s", text);
    ImGui::PopStyleColor();
    ImGui::End();
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MyGui::showNoCabineControl() const
{
    VehicleExterior* cur = params->vehicles_handler
                           ? params->vehicles_handler->getCurrentVehicle()
                           : nullptr;
    if (!cur) return;

    std::string msg = QString("Нажмите Enter для управления из кабины %1")
                            .arg(cur->current_cabine_idx + 1)
                            .toStdString();
    const char *text = msg.c_str();
    ImVec2 text_size = ImGui::CalcTextSize(text);

    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(ImVec2(text_size.x + 20, text_size.y + 20));

    ImGuiWindowFlags window_flags = 0;
    window_flags |= ImGuiWindowFlags_NoTitleBar;
    window_flags |= ImGuiWindowFlags_NoResize;
    window_flags |= ImGuiWindowFlags_NoCollapse;
    window_flags |= ImGuiWindowFlags_NoInputs;

    bool open_ptr = true;

    ImGui::PushStyleColor(ImGuiCol_WindowBg, params->hud_background);
    ImGui::Begin(u8"Состояние управления кабиной", &open_ptr, window_flags);
    ImGui::PopStyleColor();
    ImGui::PushStyleColor(ImGuiCol_Text, params->hud_warning_text);
    ImGui::Text(u8"%s", text);
    ImGui::PopStyleColor();
    ImGui::End();
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MyGui::showTrainRenameDialog() const
{
    static char train_name[256] = "";

    int w = 300;
    int h = 70;

    ImGui::SetNextWindowSize(ImVec2(w, h));

    ImGuiIO &io = ImGui::GetIO();

    ImVec2 content_size = io.DisplaySize;

    ImGui::SetNextWindowPos(ImVec2( (content_size.x - w) / 2, (content_size.y - h) / 2));

    ImGuiWindowFlags window_flags = 0;
    window_flags |= ImGuiWindowFlags_NoResize;
    window_flags |= ImGuiWindowFlags_NoCollapse;

    bool open_ptr = true;

    ImGui::Begin(u8"Задать имя поезда", &open_ptr, window_flags);

    float tw = 280;
    float offset_x = (w - tw) / 2.0f;

    ImGui::SetCursorPosX(offset_x);
    ImGui::SetNextItemWidth(tw);
    ImGui::SetKeyboardFocusHere();

    if (ImGui::InputText(u8"", train_name, sizeof(train_name)))
    {
        //params->is_show_trane_rename_dialog = false;
    }

    if (ImGui::IsKeyPressed(ImGuiKey_Enter))
    {
        params->is_show_trane_rename_dialog = false;

        if (params->tcp_client != nullptr)
        {
            // Здесь отправим данные серверу
            params->tcp_client->sendNewTrainName(params->vehicles_handler->getCurrentTrainIndex(), QString(train_name));
        }
    }

    ImGui::End();
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MyGui::showPauseState() const
{
    QString text = QString("ПAУЗА\nДля возобновления игры нажмите Pause");

    ImGuiIO &io = ImGui::GetIO();
    ImVec2 content_size = io.DisplaySize;

    // Предварительный расчёт габаритов текста для центрирования окна
    ImVec2 text_size = ImGui::CalcTextSize(text.toStdString().c_str());

    // Центрируем окно по середине экрана
    ImGui::SetNextWindowPos(ImVec2(
        (content_size.x - text_size.x) * 0.5f,
        (content_size.y - text_size.y) * 0.5f
        ));
    ImGui::SetNextWindowSize(ImVec2(text_size.x + 20, text_size.y + 20));

    ImGuiWindowFlags window_flags = 0;
    window_flags |= ImGuiWindowFlags_NoTitleBar;
    window_flags |= ImGuiWindowFlags_NoResize;
    window_flags |= ImGuiWindowFlags_NoCollapse;
    window_flags |= ImGuiWindowFlags_NoInputs;

    bool open_ptr = true;

    // Полупрозрачный фон для лучшей читаемости
    ImGui::PushStyleColor(ImGuiCol_WindowBg, params->hud_background);
    ImGui::Begin(u8"Пауза", &open_ptr, window_flags);
    ImGui::PopStyleColor();

    // Красный цвет текста
    ImGui::PushStyleColor(ImGuiCol_Text, params->hud_warning_text);

    // Построчное центрирование текста
    QStringList lines = text.split('\n');
    for (const QString &line : lines)
    {
        QByteArray line_utf8 = line.toUtf8();
        ImVec2 line_size = ImGui::CalcTextSize(line_utf8.constData());
        float cursor_x = (ImGui::GetWindowWidth() - line_size.x) * 0.5f;
        ImGui::SetCursorPosX(cursor_x);
        ImGui::Text("%s", line_utf8.constData());
    }

    ImGui::PopStyleColor();
    ImGui::End();
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MyGui::showHUD() const
{
    // Тулбар с кнопками включения/выключения виджетов
    const float bar_height = hudTopOffset();
    const ImVec2 display_size = ImGui::GetIO().DisplaySize;

    const float total_w = 600.0f;

    ImGui::SetNextWindowPos(ImVec2((display_size.x - total_w) * 0.5f, 0.0f));
    ImGui::SetNextWindowSize(ImVec2(total_w, bar_height));

    ImGuiWindowFlags bar_flags = 0;
    bar_flags |= ImGuiWindowFlags_NoTitleBar;
    bar_flags |= ImGuiWindowFlags_NoResize;
    bar_flags |= ImGuiWindowFlags_NoCollapse;
    bar_flags |= ImGuiWindowFlags_NoScrollbar;

    bool open_ptr = true;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, params->hud_background);
    ImGui::Begin(u8"Панель HUD", &open_ptr, bar_flags);
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();

    ImGui::PushStyleColor(ImGuiCol_Button, params->hud_button_off);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, params->hud_button_hovered);
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, params->hud_button_on);

    float gap = 8.0f;
    float pad = gap;
    // Последняя кнопка ("Номера поездов") делается шире остальных
    float last_btn_w = 185.0f;
    float btn_w = (total_w - pad * 2 - gap * 3 - last_btn_w) / 4.0f;
    float btn_h = ImGui::GetWindowHeight() - 4.0f;

    ImGui::SetCursorPos(ImVec2(pad, 2.0f));
    ImGui::PushID("hud_profile");
    if (params->hud_show_profile)
        ImGui::PushStyleColor(ImGuiCol_Button, params->hud_button_on);
    if (ImGui::Button(u8"Профиль", ImVec2(btn_w, btn_h)))
        params->hud_show_profile = !params->hud_show_profile;
    if (params->hud_show_profile)
        ImGui::PopStyleColor();
    ImGui::PopID();

    ImGui::SetCursorPos(ImVec2(pad + (btn_w + gap), 2.0f));

    // Кнопка "График" — неактивна, если данных нет
    const bool has_timetable = (params->vehicles_handler)
        ? !params->vehicles_handler->getTimetable().stations.empty() : false;
    ImGui::PushID("hud_timetable");
    if (!has_timetable)
    {
        ImGui::PushStyleColor(ImGuiCol_Button, params->hud_button_inactive);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, params->hud_button_inactive);
        ImGui::PushStyleColor(ImGuiCol_Text, params->hud_button_inactive_text);
    }
    else if (params->hud_show_timetable)
    {
        ImGui::PushStyleColor(ImGuiCol_Button, params->hud_button_on);
    }
    if (ImGui::Button(u8"График", ImVec2(btn_w, btn_h)) && has_timetable)
        params->hud_show_timetable = !params->hud_show_timetable;
    if (!has_timetable)
    {
        ImGui::PopStyleColor();
        ImGui::PopStyleColor();
        ImGui::PopStyleColor();
    }
    else if (params->hud_show_timetable)
    {
        ImGui::PopStyleColor();
    }
    ImGui::PopID();

    ImGui::SetCursorPos(ImVec2(pad + (btn_w + gap) * 2, 2.0f));

    // Кнопка "Поезда"
    ImGui::PushID("hud_list");
    if (params->hud_show_trains_list)
        ImGui::PushStyleColor(ImGuiCol_Button, params->hud_button_on);
    if (ImGui::Button(u8"Поезда", ImVec2(btn_w, btn_h)))
        params->hud_show_trains_list = !params->hud_show_trains_list;
    if (params->hud_show_trains_list)
        ImGui::PopStyleColor();
    ImGui::PopID();

    ImGui::SetCursorPos(ImVec2(pad + (btn_w + gap) * 3, 2.0f));

    // Кнопка "Станции" — переключает отображение подписей станций в сцене
    const bool has_stations = (params->stations_handler != nullptr)
        && (params->stations_handler->getRootNode() != nullptr);
    ImGui::PushID("hud_stations");
    if (!has_stations)
    {
        ImGui::PushStyleColor(ImGuiCol_Button, params->hud_button_inactive);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, params->hud_button_inactive);
        ImGui::PushStyleColor(ImGuiCol_Text, params->hud_button_inactive_text);
    }
    else if (params->hud_show_stations)
    {
        ImGui::PushStyleColor(ImGuiCol_Button, params->hud_button_on);
    }
    if (ImGui::Button(u8"Станции", ImVec2(btn_w, btn_h)) && has_stations)
    {
        params->hud_show_stations = !params->hud_show_stations;
        params->stations_handler->setVisible(params->hud_show_stations);
    }
    if (!has_stations)
    {
        ImGui::PopStyleColor();
        ImGui::PopStyleColor();
        ImGui::PopStyleColor();
    }
    else if (params->hud_show_stations)
    {
        ImGui::PopStyleColor();
    }
    ImGui::PopID();

    ImGui::SetCursorPos(ImVec2(pad + (btn_w + gap) * 4, 2.0f));

    // Кнопка "Номера поездов" — переключает подписи поездов в сцене
    const bool has_train_labels = (params->train_labels_handler != nullptr)
        && (params->train_labels_handler->getRootNode() != nullptr);
    ImGui::PushID("hud_train_labels");
    if (!has_train_labels)
    {
        ImGui::PushStyleColor(ImGuiCol_Button, params->hud_button_inactive);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, params->hud_button_inactive);
        ImGui::PushStyleColor(ImGuiCol_Text, params->hud_button_inactive_text);
    }
    else if (params->hud_show_train_labels)
    {
        ImGui::PushStyleColor(ImGuiCol_Button, params->hud_button_on);
    }
    if (ImGui::Button(u8"Номера поездов", ImVec2(last_btn_w, btn_h)) && has_train_labels)
    {
        params->hud_show_train_labels = !params->hud_show_train_labels;
        params->train_labels_handler->setVisible(params->hud_show_train_labels);
    }
    if (!has_train_labels)
    {
        ImGui::PopStyleColor();
        ImGui::PopStyleColor();
        ImGui::PopStyleColor();
    }
    else if (params->hud_show_train_labels)
    {
        ImGui::PopStyleColor();
    }
    ImGui::PopID();

    // Кнопка "Подсказка" — пошаговый статус холодного запуска (как H / F1)
    {
        const float hint_btn_w = 140.0f;
        ImGui::SameLine();
        ImGui::PushID("hud_hint");
        if (params->is_show_startup_hint)
            ImGui::PushStyleColor(ImGuiCol_Button, params->hud_button_on);
        if (ImGui::Button(u8"Подсказка", ImVec2(hint_btn_w, btn_h)))
            params->is_show_startup_hint = !params->is_show_startup_hint;
        if (params->is_show_startup_hint)
            ImGui::PopStyleColor();
        ImGui::PopID();
    }

    ImGui::PopStyleColor(); // Button
    ImGui::PopStyleColor(); // ButtonHovered
    ImGui::PopStyleColor(); // ButtonActive

    ImGui::End();

    // Виджеты HUD
    if (params->vehicles_handler != _train_profile_params.vehicles_handler)
    {
        _train_profile_params.vehicles_handler = params->vehicles_handler;
    }

    if (params->traffic_lights_handler != _train_profile_params.traffic_lights_handler)
    {
        _train_profile_params.traffic_lights_handler = params->traffic_lights_handler;
    }

    if (_train_profile_widget && params->hud_show_profile)
    {
        _train_profile_widget->show(bar_height, 300.0f - 10.0f, 20.0f, 20.0f);
    }

    if (params->hud_show_timetable)
    {
        showTimetable();
    }

    // Обновляем указатель на vehicles_handler при каждом кадре
    if (params->vehicles_handler != _trains_list_params.vehicles_handler)
    {
        _trains_list_params.vehicles_handler = params->vehicles_handler;
    }

    if (params->viewer_handler != _trains_list_params.viewer_handler)
    {
        _trains_list_params.viewer_handler = params->viewer_handler;
    }

    if (params->tcp_client != _trains_list_params.tcp_client)
    {
        _trains_list_params.tcp_client = params->tcp_client;
    }

    if (_trains_list_widget && params->hud_show_trains_list)
    {
        _trains_list_widget->show();
    }
}

//------------------------------------------------------------------------------
// Плавающая карточка телеметрии ТУ10 (центр низа экрана).
// Показывается всегда в кабине (даже при выключенном HUD): по ней курсант
// видит текущий этап и главные параметры тепловоза. H - карточка чек-листа.
//------------------------------------------------------------------------------
void MyGui::showStartupStatusLine() const
{
    if (!_is_startup_vehicle)
    {
        return;     // текущая ПЕ - не ТУ10 с сигналами запуска
    }

    const int steps_num = static_cast<int>(startupSignal(TU10_SIG_STEPS_NUM));
    if (steps_num <= 0)
    {
        return;
    }

    const int step = static_cast<int>(startupSignal(TU10_SIG_STEP_CUR));
    const int done = static_cast<int>(startupSignal(TU10_SIG_STEPS_DONE));

    const float rpm = startupSignal(TU10_SIG_DIESEL_RPM) * 2150.0f;
    const float gr = startupSignal(TU10_SIG_MAIN_RES) * 10.0f;    // МПа -> кгс/см2
    const float tm = startupSignal(TU10_SIG_BRAKE_LINE) * 10.0f;
    const bool epk_ready = startupSignal(TU10_SIG_EPK_READY) > 0.5f;
    const bool klub_on = startupSignal(TU10_SIG_KLUB_POWER) > 0.5f;
    const bool klub_setup = startupSignal(TU10_SIG_KLUB_SETUP) > 0.5f;
    const bool start_ready = startupSignal(TU10_SIG_START_READY) > 0.5f;
    const bool diesel_run = startupSignal(TU10_SIG_DIESEL_RUN) > 0.5f;

    const char *step_text = (step >= 0 && step < static_cast<int>(sizeof(TU10_STARTUP_STEPS) / sizeof(TU10_STARTUP_STEPS[0])))
            ? TU10_STARTUP_STEPS[step]
            : "";

    // Плавающая карточка телеметрии по центру внизу: отступ 14 px от края
    // экрана (низ), скругление 10 px, графитовый фон с тонкой обводкой.
    const ImGuiIO &io = ImGui::GetIO();
    const float margin = 14.0f;
    // Правый внутренний отступ карточки (WindowPadding.x из beginHudCard)
    const float card_pad_x = 14.0f;

    // Шаг «пилюли»: ширина + ItemSpacing по X из beginHudCard (8 px).
    // Пилюли чуть компактнее, чтобы строка с бейджем точно помещалась между
    // карточкой рации (левый верхний угол) и подсказкой запуска (правый верх).
    const float pill_w = 156.0f;
    const float pill_step = pill_w + 8.0f;
    // 8 колонок индикаторов (ПУСК до пуска дизеля, «КЛУБ настроен» после
    // включения КЛУБ-У - на этом этапе пуск уже не актуален) + бейдж.
    const float badge_w = 150.0f;
    const float content_w = 8.0f * pill_step + badge_w;

    // Ширина карточки = контент + внутренние отступы карточки (14 по X с
    // каждой стороны) + тонкая обводка. С запасом 4 px, чтобы правый край
    // текста никогда не упирался в границу окна. На узком экране ширина
    // ограничивается, а индикаторы переносятся внутри карточки (без обрезки).
    const float card_w = std::min(content_w + 2.0f * card_pad_x + 2.0f + 4.0f,
                                  io.DisplaySize.x - 2.0f * margin);

    ImGui::SetNextWindowPos(ImVec2((io.DisplaySize.x - card_w) * 0.5f,
                                   io.DisplaySize.y - margin),
                            ImGuiCond_Always, ImVec2(0.0f, 1.0f));
    ImGui::SetNextWindowSize(ImVec2(card_w, 0.0f));

    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar |
                                   ImGuiWindowFlags_NoResize |
                                   ImGuiWindowFlags_NoMove |
                                   ImGuiWindowFlags_NoScrollbar |
                                   ImGuiWindowFlags_NoScrollWithMouse |
                                   ImGuiWindowFlags_NoInputs |
                                   ImGuiWindowFlags_NoSavedSettings |
                                   ImGuiWindowFlags_AlwaysAutoResize;

    if (!beginHudCard("##tu10_telemetry", flags))
    {
        endHudCard();
        return;
    }

    const bool all_done = (done & ((1 << steps_num) - 1)) == ((1 << steps_num) - 1);
    const float row_h = ImGui::GetTextLineHeight() + 12.0f;   // высота "пилюли"

    // --- Строка 1: текущий этап подготовки (пропорциональный шрифт,
    // одна строка во всю ширину карточки, без переноса) ---
    ImGui::PushStyleColor(ImGuiCol_Text, all_done ? _hud_done : _hud_dim);
    ImGui::TextUnformatted("ЭТАП");
    ImGui::PopStyleColor();
    ImGui::SameLine(0.0f, 10.0f);
    ImGui::PushStyleColor(ImGuiCol_Text, _hud_accent);
    ImGui::Text("%d/%d", step + 1, steps_num);
    ImGui::PopStyleColor();
    ImGui::SameLine(0.0f, 10.0f);

    {
        // Текст этапа ужимается до свободного места (например «… Shift+3»)
        // с учётом правого отступа карточки, а не переносится на вторую строку.
        const float avail_w = ImGui::GetContentRegionAvail().x - card_pad_x * 0.5f;
        const std::string text_full(step_text);
        std::string text = text_full;
        while (!text.empty() && ImGui::CalcTextSize(text.c_str()).x > avail_w)
        {
            text.pop_back();
        }
        if (text.size() < text_full.size())
        {
            text.pop_back();
            text += "...";
        }
        ImGui::PushStyleColor(ImGuiCol_Text, all_done ? _hud_done : _hud_text);
        ImGui::TextUnformatted(text.c_str());
        ImGui::PopStyleColor();
    }

    // --- Строка 2: индикаторы-«пилюли» в один ряд ---
    // Каждая «пилюля» - фиксированной ширины (ширина по содержимому в окне
    // без ввода считается от курсора, и подпись с точкой уходила вниз),
    // точка + подпись приглушённая + значение цветом состояния.
    auto pill = [this, row_h, pill_w](const char *label, const bool ok, const char *value)
    {
        ImGui::PushStyleColor(ImGuiCol_ChildBg, _hud_pill_bg);
        ImGui::PushStyleColor(ImGuiCol_Border, _hud_card_border);
        ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, _hud_radius * 0.6f);
        ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, 1.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10.0f, 4.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(6.0f, 0.0f));

        const std::string child = std::string("##pill_") + label;
        ImGui::BeginChild(child.c_str(), ImVec2(pill_w, row_h), true,
                          ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings);

        // Цветная точка состояния
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const float r = 4.0f;
        ImGui::GetWindowDrawList()->AddCircleFilled(
            ImVec2(p.x + r, p.y + ImGui::GetTextLineHeight() * 0.5f), r,
            ImGui::ColorConvertFloat4ToU32(ok ? _hud_done : _hud_accent));
        ImGui::Dummy(ImVec2(8.0f, 1.0f));
        ImGui::SameLine(0.0f, 6.0f);

        // Подпись и значение справа от неё, в одну строку
        ImGui::PushStyleColor(ImGuiCol_Text, _hud_dim);
        ImGui::TextUnformatted(label);
        ImGui::PopStyleColor();
        ImGui::SameLine(0.0f, 6.0f);
        ImGui::PushStyleColor(ImGuiCol_Text, ok ? _hud_done : _hud_accent);
        ImGui::TextUnformatted(value);
        ImGui::PopStyleColor();

        ImGui::EndChild();
        ImGui::PopStyleVar(4);
        ImGui::PopStyleColor(2);
    };

    char buf[64];

    std::snprintf(buf, sizeof(buf), "%.0f об/мин", rpm);
    pill("ДИЗЕЛЬ", diesel_run, buf);
    ImGui::SameLine();

    std::snprintf(buf, sizeof(buf), "%.1f атм", gr);
    pill("ГР", gr >= 7.5f, buf);
    ImGui::SameLine();

    std::snprintf(buf, sizeof(buf), "%.1f атм", tm);
    pill("ТМ", tm >= 4.5f, buf);
    ImGui::SameLine();

    pill("КЛУБ-У", klub_on, klub_on ? "вкл" : "выкл");
    ImGui::SameLine();

    pill("ЭПК", epk_ready, epk_ready ? "взведён" : "РБ");
    ImGui::SameLine();

    // Контроллер машиниста: положение рукоятки (шкала 3+3+0).
    //   +1 ... 0 - зона тяги «Ход» (Ход 1..Ход 3), 0 - нейтраль,
    //   0 ... -1 - зона торможения (Тормоз 1..Тормоз 3).
    {
        const float km = startupSignal(TU10_SIG_THROTTLE);
        char km_buf[64];
        if (km > 0.02f)
        {
            const int pos = static_cast<int>(km * 3.0f + 0.5f);
            std::snprintf(km_buf, sizeof(km_buf), "Ход %d", pos > 0 ? pos : 1);
            pill("КМ", true, km_buf);
        }
        else if (km < -0.02f)
        {
            const int pos = static_cast<int>(-km * 3.0f + 0.5f);
            std::snprintf(km_buf, sizeof(km_buf), "Тормоз %d", pos > 0 ? pos : 1);
            pill("КМ", false, km_buf);
        }
        else
        {
            pill("КМ", diesel_run, "0");
        }
        ImGui::SameLine();
    }

    // Статус пуска (разрешён/заблокирован) виден только до пуска дизеля,
    // чтобы ряд из семи индикаторов всегда помещался в ширину карточки.
    if (!diesel_run)
    {
        pill("ПУСК", start_ready, start_ready ? "разрешён" : "блок");
        ImGui::SameLine();
    }

    // Статус настройки КЛУБ-У показываем после его включения, когда этап
    // «L -> № маш., № поезда, 0 ос., 0 ваг., 0 т -> Enter» ещё актуален.
    // Подпись короткая, чтобы целиком помещалась в капсулу фиксированной
    // ширины (длинная «НАСТР. КЛУБ-У готово» обрезалась справа).
    if (klub_on)
    {
        pill("КЛУБ настроен", klub_setup, klub_setup ? "да" : "L+ВК");
        ImGui::SameLine();
    }

    // Единственный бейдж чек-листа: [H] Чек-лист / [H] Скрыть, когда
    // карточка открыта. Шпаргалка клавиш кранов (254, шаг 395) не
    // дублируется здесь - она есть в подвале карточки чек-листа.
    hotkeyBadge("H");
    ImGui::SameLine(0.0f, 4.0f);
    ImGui::PushStyleColor(ImGuiCol_Text, _hud_dim);
    ImGui::TextUnformatted(params->is_show_startup_hint ? "Скрыть" : "Чек-лист");
    ImGui::PopStyleColor();

    endHudCard();
}

//------------------------------------------------------------------------------
// Подсказка курсанта: пошаговый статус «холодного» запуска (H или F1).
//------------------------------------------------------------------------------
void MyGui::showStartupHint() const
{
    if (!_is_startup_vehicle)
    {
        return;
    }

    const int steps_num = static_cast<int>(startupSignal(TU10_SIG_STEPS_NUM));
    const int step = static_cast<int>(startupSignal(TU10_SIG_STEP_CUR));
    const int done = static_cast<int>(startupSignal(TU10_SIG_STEPS_DONE));

    // Окно подсказки - в правом верхнем углу. Высота подбирается по
    // содержимому (AlwaysAutoResize), поэтому строки этапов не обрезаются;
    // перенос длинного текста ограничен шириной w (см. PushTextWrapPos).
    // Ширина с запасом: строка 6-го пункта заканчивается скобкой «)»,
    // которая должна отстоять от правой рамки ровно на WindowPadding (14 px).
    const ImGuiIO &io = ImGui::GetIO();
    const float margin = 16.0f;
    // Ширина 700 px, но не уже экрана: на узком окне карточка ужимается
    const float w = std::min(700.0f, std::max(280.0f, io.DisplaySize.x - 2.0f * margin));

    // Правый край окна - у правой границы экрана (высота уточнится авто-размером)
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x - margin, margin),
                            ImGuiCond_Always, ImVec2(1.0f, 0.0f));

    // Ширина известна заранее: первый кадр окна тоже сразу прижат к правому
    // краю, без «перескока» по ширине содержимого
    ImGui::SetNextWindowSize(ImVec2(w, 0.0f), ImGuiCond_Always);

    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar |
                                   ImGuiWindowFlags_NoResize |
                                   ImGuiWindowFlags_NoCollapse |
                                   ImGuiWindowFlags_NoMove |
                                   ImGuiWindowFlags_NoSavedSettings |
                                   ImGuiWindowFlags_AlwaysAutoResize;

    if (!beginHudCard("##tu10_checklist", flags))
    {
        endHudCard();
        return;
    }
    // Перенос длинных строк по текстовой области окна: правый край текста
    // не обрезается и не наезжает на правую рамку (отступ = WindowPadding)
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x);

    // --- Заголовок карточки и фирменная красная метка ---------------
    ImGui::PushStyleColor(ImGuiCol_Text, _hud_text);
    ImGui::TextUnformatted("ПОДГОТОВКА ТУ10");
    ImGui::PopStyleColor();
    ImGui::SameLine(0.0f, 6.0f);
    ImGui::PushStyleColor(ImGuiCol_Text, _hud_accent);
    ImGui::TextUnformatted("К РЕЙСУ");
    ImGui::PopStyleColor();

    if (steps_num <= 0)
    {
        ImGui::PushStyleColor(ImGuiCol_Text, _hud_dim);
        ImGui::TextUnformatted("Ожидание данных тепловоза...");
        ImGui::PopStyleColor();
        ImGui::PopTextWrapPos();
        endHudCard();
        return;
    }

    // --- Прогресс-бар «шаг / 10» в фирменном красном ------------------
    int done_count = 0;
    for (int i = 0; i < steps_num; ++i)
    {
        if (done & (1 << i)) ++done_count;
    }

    ImGui::PushStyleColor(ImGuiCol_Text, _hud_dim);
    ImGui::TextUnformatted("ГОТОВНОСТЬ");
    ImGui::PopStyleColor();
    ImGui::SameLine();

    const float bar_h = 6.0f;
    const float bar_w = w - ImGui::GetCursorPosX() - ImGui::GetStyle().WindowPadding.x - 86.0f;
    const ImVec2 bar_p = ImGui::GetCursorScreenPos();
    const float bar_y = bar_p.y + (ImGui::GetTextLineHeight() - bar_h) * 0.5f;
    ImDrawList *dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(ImVec2(bar_p.x, bar_y),
                      ImVec2(bar_p.x + bar_w, bar_y + bar_h),
                      ImGui::ColorConvertFloat4ToU32(_hud_pill_bg), bar_h * 0.5f);
    const float progress = static_cast<float>(done_count) / static_cast<float>(steps_num);
    if (progress > 0.0f)
    {
        dl->AddRectFilled(ImVec2(bar_p.x, bar_y),
                          ImVec2(bar_p.x + bar_w * progress, bar_y + bar_h),
                          ImGui::ColorConvertFloat4ToU32(_hud_accent), bar_h * 0.5f);
    }
    ImGui::Dummy(ImVec2(bar_w, ImGui::GetTextLineHeight()));
    ImGui::SameLine();
    ImGui::PushStyleColor(ImGuiCol_Text, _hud_text);
    ImGui::Text("%d / %d", done_count, steps_num);
    ImGui::PopStyleColor();

    // --- Список этапов ----------------------------------------------
    // Текущий - белым с красной меткой ▶, выполненные - приглушённым
    // зелёным ✓, предстоящие - приглушённым серым.
    ImGui::Separator();

    for (int i = 0; i < steps_num; ++i)
    {
        const bool is_done = (done & (1 << i)) != 0;
        const bool is_current = (i == step) && !is_done;

        const ImVec4 row_col = is_done ? _hud_done : (is_current ? _hud_text : _hud_dim);

        ImGui::PushStyleColor(ImGuiCol_Text, is_current ? _hud_accent : row_col);
        ImGui::TextUnformatted(is_done ? "\xE2\x9C\x93" : (is_current ? "\xE2\x96\xB6" : "\xE2\x97\x8B"));
        ImGui::PopStyleColor();

        ImGui::SameLine(0.0f, 6.0f);
        ImGui::PushStyleColor(ImGuiCol_Text, row_col);
        ImGui::Text("%s", TU10_STARTUP_STEPS[i]);
        ImGui::PopStyleColor();
    }
    ImGui::PopTextWrapPos();

    // --- Подвал: шпаргалка по кранам --------------------------------
    ImGui::Separator();
    hotkeyBadge("T");
    ImGui::SameLine(0.0f, 4.0f);
    ImGui::PushStyleColor(ImGuiCol_Text, _hud_dim);
    ImGui::TextUnformatted("кран 395 -> II (зарядка ТМ)");
    ImGui::PopStyleColor();

    hotkeyBadge("[");
    ImGui::SameLine(0.0f, 4.0f);
    hotkeyBadge("]");
    ImGui::SameLine(0.0f, 4.0f);
    ImGui::PushStyleColor(ImGuiCol_Text, _hud_dim);
    ImGui::TextUnformatted("кран 254 - вниз / вверх");
    ImGui::PopStyleColor();

    hotkeyBadge("Space");
    ImGui::SameLine(0.0f, 4.0f);
    hotkeyBadge("-");
    ImGui::SameLine(0.0f, 4.0f);
    ImGui::PushStyleColor(ImGuiCol_Text, _hud_dim);
    ImGui::TextUnformatted("шаг крана 395");
    ImGui::PopStyleColor();

    // --- Подвал: шпаргалка по настройке КЛУБ-У ----------------------
    ImGui::Separator();
    hotkeyBadge("L");
    ImGui::SameLine(0.0f, 4.0f);
    ImGui::PushStyleColor(ImGuiCol_Text, _hud_dim);
    ImGui::TextUnformatted("поездные характеристики КЛУБ-У (№ маш., № поезда, 0/0/0)");
    ImGui::PopStyleColor();

    hotkeyBadge("D");
    ImGui::SameLine(0.0f, 4.0f);
    ImGui::PushStyleColor(ImGuiCol_Text, _hud_dim);
    ImGui::TextUnformatted("следующее поле (▼), Enter - подтвердить ввод (ВК)");
    ImGui::PopStyleColor();

    endHudCard();
}

//------------------------------------------------------------------------------
void MyGui::showTabletBadge(const uint32_t device_id) const
{
    const ImVec2 d = ImGui::GetIO().DisplaySize;
    const ImVec2 p(d.x-16.0f-172.0f,d.y-14.0f-46.0f), q(p.x+172.0f,p.y+46.0f);
    ImGui::SetNextWindowPos(p,ImGuiCond_Always); ImGui::SetNextWindowSize(ImVec2(172,46),ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(0.0f);
    ImGui::Begin("##tablet_badge",nullptr,ImGuiWindowFlags_NoDecoration|ImGuiWindowFlags_NoSavedSettings|ImGuiWindowFlags_NoScrollbar|ImGuiWindowFlags_NoNav);
    ImDrawList *dl=ImGui::GetWindowDrawList();
    dl->AddRectFilled(p,q,IM_COL32(22,26,32,238),8.0f); dl->AddRect(p,q,IM_COL32(42,49,61,255),8.0f);
    dl->AddRectFilled(p,ImVec2(p.x+4,q.y),IM_COL32(226,35,26,255),3.0f);
    if (!_tablet_badge_icon) _tablet_badge_icon = vsgImGui::Texture::create(deviceBadgeIconImage("icon_tablet.png"));
    if (_tablet_badge_icon && _tablet_badge_icon_device != device_id && params->viewer)
    {
        vsg::ref_ptr<vsg::Viewer> badge_viewer = params->viewer;
        if (badge_viewer && badge_viewer->compileManager && badge_viewer->compileManager->compile(_tablet_badge_icon))
            _tablet_badge_icon_device = device_id;
    }
    if (_tablet_badge_icon && _tablet_badge_icon->id(device_id) != ImTextureID{})
    {
        ImGui::SetCursorScreenPos(ImVec2(p.x+15,p.y+11));
        ImGui::Image(ImTextureRef(_tablet_badge_icon->id(device_id)),ImVec2(24,24));
    }
    ImGui::SetCursorScreenPos(ImVec2(p.x+48,p.y+14)); ImGui::TextColored(ImVec4(.9f,.91f,.94f,1),"Планшет [Tab]");
    ImGui::SetCursorScreenPos(p); ImGui::InvisibleButton("##tablet_restore",ImVec2(172,46));
    if(ImGui::IsItemHovered()){ImGui::SetMouseCursor(ImGuiMouseCursor_Hand); ImGui::SetTooltip("Развернуть планшет [Tab]");}
    if(ImGui::IsItemClicked())
    {
        tablet_anim_target = true;
        params->tablet_minimized = false;
        params->is_show_tablet = true;
    }
    ImGui::End();
}

void MyGui::showServiceTablet(const uint32_t device_id) const
{
    if (!_tablet_texture)
        if (auto image=tabletSpriteImage()) _tablet_texture=vsgImGui::Texture::create(image);
    vsg::ref_ptr<vsg::Viewer> viewer=params->viewer;
    if (_tablet_texture && _tablet_texture_device!=device_id && viewer && viewer->compileManager)
        if (viewer->compileManager->compile(_tablet_texture)) _tablet_texture_device=device_id;

    const ImVec2 d=ImGui::GetIO().DisplaySize;
    const float eased = 1.0f - std::pow(1.0f - tablet_anim_t, 3.0f);
    const float scale = 0.85f + 0.15f * eased;
    const float h=600.0f * scale, w=h*1280.0f/905.0f;
    const float full_h=std::min(600.0f, d.y*0.94f), full_w=full_h*1280.0f/905.0f;
    const ImVec2 target((d.x-full_w)*0.5f,(d.y-full_h)*0.5f);
    const ImVec2 badge(d.x-16.0f-172.0f,d.y-14.0f-46.0f);
    const ImVec2 origin(target.x + (badge.x-target.x)*(1.0f-eased),
                        target.y + (badge.y-target.y)*(1.0f-eased));
    ImGui::SetNextWindowPos(origin,ImGuiCond_Always); ImGui::SetNextWindowSize(ImVec2(w,h),ImGuiCond_Always);
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, eased);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,ImVec2(0,0));
    ImGui::Begin("##service_tablet",nullptr,ImGuiWindowFlags_NoBackground|ImGuiWindowFlags_NoDecoration|ImGuiWindowFlags_NoSavedSettings|ImGuiWindowFlags_NoScrollbar);
    ImGui::PushID("tablet_home");
    if (!_tablet_logo_texture)
        if (auto logo=tabletLogoImage()) _tablet_logo_texture=vsgImGui::Texture::create(logo);
    if (_tablet_logo_texture && _tablet_logo_texture_device!=device_id && viewer && viewer->compileManager)
        if (viewer->compileManager->compile(_tablet_logo_texture)) _tablet_logo_texture_device=device_id;
    ImDrawList *dl=ImGui::GetWindowDrawList();
    if (_tablet_texture && _tablet_texture->id(device_id) != ImTextureID{})
        ImGui::Image(ImTextureRef(_tablet_texture->id(device_id)),ImVec2(w,h));
    const ImVec2 a(origin.x+w*117.0f/1280.0f,origin.y+h*66.0f/905.0f);
    const ImVec2 b(origin.x+w*1176.0f/1280.0f,origin.y+h*780.0f/905.0f);
    const ImVec2 fill_min(a.x-3.0f,a.y-3.0f), fill_max(b.x+3.0f,b.y+3.0f);
    dl->AddRectFilled(fill_min,fill_max,IM_COL32(11,13,17,255),7.0f);
    // Кнопка Home на спрайте: центр (644,824), овальная рамка ~84x36 px.
    const ImVec2 home_min(origin.x+w*602.0f/1280.0f,origin.y+h*806.0f/905.0f);
    const ImVec2 home_max(origin.x+w*686.0f/1280.0f,origin.y+h*842.0f/905.0f);
    const ImVec2 mouse=ImGui::GetIO().MousePos;
    const bool home_hover=mouse.x>=home_min.x&&mouse.x<=home_max.x&&mouse.y>=home_min.y&&mouse.y<=home_max.y;
    if(home_hover){ ImGui::SetMouseCursor(ImGuiMouseCursor_Hand); ImGui::SetTooltip("Включить / выключить планшет");
        dl->AddRectFilled(ImVec2(home_min.x-5,home_min.y-4),ImVec2(home_max.x+5,home_max.y+4),IM_COL32(226,35,26,65),14.0f); }
    if(home_hover&&ImGui::IsMouseClicked(ImGuiMouseButton_Left)){
        std::thread([]{ Beep(950,28); }).detach();
        if(params->tablet_power_state==2) params->tablet_power_state=0;
        else if(params->tablet_power_state==0){ params->tablet_power_state=1; params->tablet_boot_started=std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
    }
    if(params->tablet_power_state==1){
        const double now=std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
        const float progress=static_cast<float>(std::clamp((now-params->tablet_boot_started)/2.0,0.0,1.0));
        if(progress>=1.0f) params->tablet_power_state=2;
        else {
            dl->AddRectFilled(fill_min,fill_max,IM_COL32(17,20,26,255),7.0f);
            const ImVec2 center((a.x+b.x)*0.5f,(a.y+b.y)*0.5f);
            const float logo_w=270.0f;
            float logo_h=64.0f;
            if(_tablet_logo_texture && _tablet_logo_texture->id(device_id)!=ImTextureID{}){
                const float ratio=static_cast<float>(_tablet_logo_texture->width)/static_cast<float>(_tablet_logo_texture->height);
                logo_h=logo_w/std::max(0.1f,ratio);
                const ImVec2 lo(center.x-logo_w*0.5f,center.y-logo_h*0.5f-14.0f);
                ImGui::GetWindowDrawList()->AddImage(ImTextureRef(_tablet_logo_texture->id(device_id)),lo,ImVec2(lo.x+logo_w,lo.y+logo_h));
            }
            const ImVec2 bar(center.x-150,center.y+logo_h*0.5f+10.0f); dl->AddRectFilled(bar,ImVec2(bar.x+300,bar.y+8),IM_COL32(43,51,64,255),4);
            dl->AddRectFilled(bar,ImVec2(bar.x+300*progress,bar.y+8),IM_COL32(226,35,26,255),4);
            ImGui::PopID(); ImGui::PopStyleVar(2); ImGui::End(); return;
        }
    }
    if(params->tablet_power_state==0){
        dl->AddRectFilled(fill_min,fill_max,IM_COL32(11,13,17,255),7.0f);
        const char *off="ПЛАНШЕТ ВЫКЛЮЧЕН"; const char *hint="Нажмите кнопку «Домой» внизу корпуса";
        const ImVec2 center((a.x+b.x)*0.5f,(a.y+b.y)*0.5f);
        const float tw=ImGui::CalcTextSize(off).x, hw=ImGui::CalcTextSize(hint).x;
        dl->AddText(ImVec2(center.x-tw*0.5f,center.y-18),IM_COL32(118,124,134,255),off);
        dl->AddText(ImVec2(center.x-hw*0.5f,center.y+12),IM_COL32(88,94,104,255),hint);
        ImGui::PopID(); ImGui::PopStyleVar(2); ImGui::End(); return;
    }
    // Весь интерактивный экран планшета рисуется только внутри его матрицы.
    // Это защищает 3D-фон от рамок карточек и элементов ImGui при масштабировании.
    const ImVec2 screen_min(a.x, a.y);
    const ImVec2 screen_max(b.x, b.y);
    dl->PushClipRect(screen_min, screen_max, true);
    dl->AddRectFilled(fill_min,fill_max,IM_COL32(20,24,31,255),7.0f);
    const float screen_h=screen_max.y-screen_min.y;
    const float pad=std::clamp(screen_h*0.035f,10.0f,24.0f);
    const float content_l=screen_min.x+pad, content_r=screen_max.x-pad;
    const float content_w=content_r-content_l;
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding,6.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,ImVec2(10,7));
    ImGui::PushStyleColor(ImGuiCol_Button,IM_COL32(27,32,40,255));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered,IM_COL32(38,45,56,255));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive,IM_COL32(226,35,26,255));
    ImGui::PushStyleColor(ImGuiCol_Header,IM_COL32(226,35,26,255));
    ImGui::PushStyleColor(ImGuiCol_HeaderHovered,IM_COL32(38,45,56,255));
    ImGui::PushStyleColor(ImGuiCol_HeaderActive,IM_COL32(226,35,26,255));
    ImGui::PushStyleColor(ImGuiCol_Text,IM_COL32(235,238,243,255));
    const float head_y=screen_min.y+pad;
    ImGui::SetCursorScreenPos(ImVec2(content_l,head_y));
    dl->AddRectFilled(ImVec2(content_l,head_y-1),ImVec2(content_l+4,head_y+ImGui::GetTextLineHeight()+2),IM_COL32(226,35,26,255),2.0f);
    ImGui::SetCursorScreenPos(ImVec2(content_l+10,head_y));
    ImGui::TextUnformatted("КПК «МАГИСТРАЛЬ»");
    ImGui::SameLine(content_r-70);
    if(ImGui::SmallButton("[—] Tab"))
    {
        tablet_anim_target = false;
        params->tablet_minimized = true;
        params->is_show_tablet = false;
    }
    if(ImGui::IsItemHovered()) ImGui::SetTooltip("Свернуть планшет [Tab]");
    const float row_h=std::clamp(screen_h*0.065f,26.0f,38.0f);
    const float tabs_y=head_y+ImGui::GetTextLineHeight()+pad*0.65f;
    ImGui::SetCursorScreenPos(ImVec2(content_l,tabs_y));
    const char *tabs[]={"Состояние поезда","Чек-лист","Горячие клавиши"};
    const float gap=std::clamp(content_w*0.012f,4.0f,10.0f), tab_w=(content_w-gap*2)/3.0f;
    params->tablet_tab=std::clamp(params->tablet_tab,0,2);
    for(int i=0;i<3;++i){
        if(i) ImGui::SameLine(0,gap);
        ImGui::PushID(i); ImGui::PushStyleColor(ImGuiCol_Button,params->tablet_tab==i?IM_COL32(226,35,26,255):IM_COL32(27,32,40,255));
        if(ImGui::Button(tabs[i],ImVec2(tab_w,row_h))) params->tablet_tab=i;
        ImGui::PopStyleColor(); ImGui::PopID();
    }
    const float body_y=tabs_y+row_h+pad*0.65f;
    const float body_bottom=screen_max.y-pad;
    const float body_h=std::max(1.0f,body_bottom-body_y);
    ImGui::SetCursorScreenPos(ImVec2(content_l,body_y));
    const float panel_right=b.x;
    ImGui::PushTextWrapPos(panel_right-32.0f);
    auto card=[&](const ImVec2 &p,const ImVec2 &sz){
        const float left=std::max(p.x,screen_min.x);
        const float right=std::min(p.x+sz.x,screen_max.x);
        if(right<=left) return;
        const ImVec2 cp(left,p.y), cq(right,p.y+sz.y);
        dl->AddRectFilled(cp,cq,IM_COL32(26,31,40,255),7);
        dl->AddRect(cp,cq,IM_COL32(43,51,64,255),7);
    };
    const ImVec4 accent(0.886f,0.137f,0.102f,1), dim(.60f,.64f,.70f,1), green(.48f,.78f,.58f,1), amber(1.0f,.72f,.30f,1);
    const float gap_y=std::clamp(body_h*0.018f,4.0f,10.0f);
    const float title_h=ImGui::GetTextLineHeight()+gap_y;
    const float title_y=body_y;
    if(params->tablet_tab==0){
        const float speed=startupSignal(0)*60.0f, reverser=startupSignal(TU10_SIG_DIRECTION);
        const float km=std::clamp(startupSignal(TU10_SIG_THROTTLE),-1.0f,1.0f);
        const float rpm=startupSignal(TU10_SIG_DIESEL_RPM)*2150.0f;
        const float gr=startupSignal(TU10_SIG_MAIN_RES)*10.0f, tm=startupSignal(TU10_SIG_BRAKE_LINE)*10.0f, tc=startupSignal(7)*4.0f;
        const int k395=static_cast<int>(std::lround(startupSignal(TU10_SIG_KRAN395)*6.0f))+1;
        const int km_pos=km>0.02f?static_cast<int>(std::lround(km*3.0f)):km<-.02f? -static_cast<int>(std::lround(-km*3.0f)):0;
        const char *rev=reverser>.5f?"Вперёд":reverser<-.5f?"Назад":"Нейтраль";
        char traction[32]; if(km_pos==0) std::snprintf(traction,sizeof(traction),"0"); else std::snprintf(traction,sizeof(traction),km_pos>0?"Ход %d":"Тормоз %d",std::abs(km_pos));
        const float cell_gap=std::clamp(content_w*0.012f,5.0f,12.0f), cell_w=(content_w-cell_gap*2)/3.0f;
        const float cell_h=std::max(38.0f,(body_h-title_h-gap_y*3)/4.0f);
        const char *labels[]={"СКОРОСТЬ","КОНТРОЛЛЕР","РЕВЕРСОР","ДИЗЕЛЬ","ГЛАВНЫЙ РЕЗЕРВУАР","ТОРМОЗНАЯ МАГИСТРАЛЬ","ТОРМОЗНЫЕ ЦИЛИНДРЫ","КРАН МАШИНИСТА №395","КРАН ВСПОМОГАТЕЛЬНЫЙ №254","АККУМУЛЯТОРНАЯ БАТАРЕЯ","КОМПРЕССОР","ЭПК / КЛУБ-У"};
        char vals[12][64];
        std::snprintf(vals[0],64,"%.1f км/ч",speed); std::snprintf(vals[1],64,"%s",traction); std::snprintf(vals[2],64,"%s",rev);
        std::snprintf(vals[3],64,"%.0f об/мин",rpm); std::snprintf(vals[4],64,"%.1f кгс/см²",gr); std::snprintf(vals[5],64,"%.1f кгс/см²",tm); std::snprintf(vals[6],64,"%.1f кгс/см²",tc);
        std::snprintf(vals[7],64,"Положение %d",k395); std::snprintf(vals[8],64,"%s",startupSignal(TU10_SIG_KRAN254)<.05f?"Отпуск":"Торможение");
        std::snprintf(vals[9],64,"%s",startupSignal(11)>.5f?"ВКЛ":"ВЫКЛ"); std::snprintf(vals[10],64,"%s",gr>=7.0f?"РАБОТА":"ОЖИДАНИЕ");
        std::snprintf(vals[11],64,"ЭПК %s · КЛУБ %s",startupSignal(TU10_SIG_EPK_READY)>.5f?"ВКЛ":"ВЫКЛ",startupSignal(TU10_SIG_KLUB_POWER)>.5f?"ВКЛ":"ВЫКЛ");
        ImGui::SetCursorScreenPos(ImVec2(content_l,title_y)); ImGui::TextColored(accent,"СОСТОЯНИЕ ПОЕЗДА · ТУ10М-001");
        for(int i=0;i<12;++i){ const int col=i%3,row=i/3; const float x=content_l+col*(cell_w+cell_gap), y=body_y+title_h+row*(cell_h+gap_y); card(ImVec2(x,y),ImVec2(cell_w,cell_h)); ImGui::SetCursorScreenPos(ImVec2(x+9,y+6)); ImGui::PushFont(ImGui::GetFont(),11.0f); ImGui::TextColored(dim,"%s",labels[i]); ImGui::PopFont(); ImGui::SetCursorScreenPos(ImVec2(x+9,y+cell_h*.54f)); const bool attention=(i==4&&gr<7.0f)||(i==5&&tm<4.5f)||(i==9&&startupSignal(11)<.5f)||(i==11&&(startupSignal(TU10_SIG_EPK_READY)<.5f||startupSignal(TU10_SIG_KLUB_POWER)<.5f)); ImGui::TextColored(attention?amber:green,"%s",vals[i]); }
        const float sig_y=body_y+title_h+4*(cell_h+gap_y); if(sig_y+cell_h<=body_bottom){ card(ImVec2(content_l,sig_y),ImVec2(content_w,cell_h)); ImGui::SetCursorScreenPos(ImVec2(content_l+10,sig_y+7)); ImGui::TextColored(dim,"ЛОКОМОТИВНЫЙ СВЕТОФОР"); ImGui::SetCursorScreenPos(ImVec2(content_l+10,sig_y+cell_h*.55f)); ImGui::TextColored(amber,"Сигнал не передаётся в доступных данных ТУ10"); }
    } else if(params->tablet_tab==1){
        const int done=static_cast<int>(startupSignal(TU10_SIG_STEPS_DONE));
        const char *steps[]={"Включить аккумуляторную батарею («Масса»)","Запустить дизель и дождаться устойчивого холостого хода","Включить компрессор и накачать давление в ГР","Включить приборы безопасности: КЛУБ-У и ключ ЭПК","Зарядить тормозную магистраль и проверить тормоза","Получить задание у инструктора и доложить ДСП по поездной связи","Установить реверс вперёд, отпустить тормоза и тронуться","Проследовать до ст. Волгодонская и выполнить мягкую прицепку к составу"};
        ImGui::SetCursorScreenPos(ImVec2(content_l,title_y)); ImGui::TextColored(accent,"ЧЕК-ЛИСТ СМЕНЫ · %d / 8",__builtin_popcount(static_cast<unsigned>(done)&255));
        const float step_gap=std::clamp(body_h*.012f,3.0f,7.0f), step_h=(body_h-title_h-step_gap*7)/8.0f;
        for(int i=0;i<8;++i){
            const bool ok=(done&(1<<i))!=0;
            const float y=body_y+title_h+i*(step_h+step_gap), text_y=y+(step_h-ImGui::GetTextLineHeight())*.5f;
            card(ImVec2(content_l,y),ImVec2(content_w,step_h));
            ImGui::PushFont(ImGui::GetFont(),13.0f);
            ImGui::SetCursorScreenPos(ImVec2(content_l+9,text_y)); ImGui::TextColored(ok?green:accent,"%02d",i+1);
            ImGui::SetCursorScreenPos(ImVec2(content_l+39,text_y)); ImGui::PushTextWrapPos(content_r-10); ImGui::TextColored(ok?green:_hud_text,"%s",steps[i]); ImGui::PopTextWrapPos();
            ImGui::PopFont();
        }
    } else {
        ImGui::SetCursorScreenPos(ImVec2(content_l,title_y)); ImGui::TextColored(accent,"ГОРЯЧИЕ КЛАВИШИ · КАБИНА ТУ10М-001");
        const float col_gap=std::clamp(content_w*.025f,8.0f,18.0f), col_w=(content_w-col_gap)/2.0f;
        const char *group_titles[]={"ПУСК И ТЯГА","ТОРМОЗА","БЕЗОПАСНОСТЬ И СВЯЗЬ"};
        const char *group_items[][5]={{"Shift+7 — АБ «Масса»","Shift+1 / Shift+2 — ЭСУД / приборы","Shift+3 — «Управление»","S — запуск дизеля · W/S — реверс","A/D — контроллер · X — быстрый 0"},{"' / ; — кран 395 вверх / вниз","T — кран 395 в поездное положение","B — экстренное торможение (395, VI)","[ / ] — кран 254: управление по кабине","Space / - — дублирующий шаг крана 395"},{"Shift+8 — КЛУБ-У · Shift+9 — ключ ЭПК","K / C / RShift — бдительность РБ","F — разговор с инструктором","V — поездная радиосвязь с ДСП","Tab — планшет · F1/H — подсказка"}};
        const int counts[]={5,5,5};
        for(int g=0;g<3;++g){ const int col=g==0?0:1,row=g==0?0:g-1; const float x=content_l+col*(col_w+col_gap), y=body_y+title_h+row*(body_h-title_h)*.51f; const float h=g==0?(body_h-title_h)*.48f:(body_h-title_h)*.48f; card(ImVec2(x,y),ImVec2(col_w,h)); ImGui::SetCursorScreenPos(ImVec2(x+10,y+8)); ImGui::TextColored(accent,"%s",group_titles[g]); const float line_h=(h-34.0f)/counts[g]; for(int j=0;j<counts[g];++j){ ImGui::SetCursorScreenPos(ImVec2(x+10,y+30+j*line_h)); ImGui::PushFont(ImGui::GetFont(),12.0f); ImGui::PushTextWrapPos(x+col_w-8); ImGui::TextWrapped("%s",group_items[g][j]); ImGui::PopTextWrapPos(); ImGui::PopFont(); } }
        const float cam_y=body_y+title_h+(body_h-title_h)*.51f; card(ImVec2(content_l,cam_y),ImVec2(col_w, (body_h-title_h)*.48f)); ImGui::SetCursorScreenPos(ImVec2(content_l+10,cam_y+8)); ImGui::TextColored(accent,"КАМЕРА");
        const char *camera_items[]={"F1 — кабина машиниста","F2 — внешний вид состава","F3 — свободная камера","ПКМ + мышь — обзор в кабине"};
        const float camera_line_h=std::max(15.0f,((body_h-title_h)*.48f-40.0f)/4.0f);
        for(int i=0;i<4;++i){ ImGui::SetCursorScreenPos(ImVec2(content_l+10,cam_y+31+i*camera_line_h)); ImGui::PushFont(ImGui::GetFont(),12.0f); ImGui::PushTextWrapPos(content_l+col_w-8); ImGui::TextWrapped("%s",camera_items[i]); ImGui::PopTextWrapPos(); ImGui::PopFont(); }
    }
    ImGui::PopClipRect();
    ImGui::PopTextWrapPos(); ImGui::PopStyleColor(7); ImGui::PopStyleVar(2); ImGui::PopID(); ImGui::PopStyleVar(2); ImGui::End();
}

void MyGui::showTimetable() const
{
    // Получаем данные о графике
    autopilot_timetable_t timetable = params->vehicles_handler->getTimetable();

    // Если данные пустые - на выход
    if (timetable.stations.empty())
    {
        return;
    }

    // Число строк в таблице графика
    size_t rows_count = timetable.stations.size() - timetable.start_station_idx;

    // Высота окна
    float lineHeightWithSpacing = ImGui::GetTextLineHeightWithSpacing();
    float h = lineHeightWithSpacing * (rows_count + 3);
    // Ширина окна
    float w = 500.0;

    ImGui::SetNextWindowSize(ImVec2(w, h));
    ImGui::SetNextWindowPos(ImVec2(0.0, 300.0));

    ImGuiWindowFlags window_flags = 0;
    window_flags |= ImGuiWindowFlags_NoTitleBar;
    window_flags |= ImGuiWindowFlags_NoResize;
    window_flags |= ImGuiWindowFlags_NoCollapse;
    window_flags |= ImGuiWindowFlags_NoInputs;

    bool open_ptr = true;

    QString title = QString("Поезд %1 %2 %3 %4 %5").arg(timetable.train_name.leftJustified(9))
                        .arg(QString("Приб.").leftJustified(5))
                        .arg(QString("Отпр.").leftJustified(5))
                        .arg(QString("Факт. приб.").leftJustified(10))
                        .arg(QString("Факт. отпр.").leftJustified(10));

    ImGui::PushStyleColor(ImGuiCol_WindowBg, params->hud_background);
    ImGui::Begin(u8"Нормативный график", &open_ptr, window_flags);
    ImGui::PopStyleColor();

    QString time = QString("Время: %1 Дист. до цели: %2 м")
                       .arg(params->sim_time->time.getString(), 8)
                       .arg(timetable.target_station_dist, 7, 'f', 1);

    ImGui::Text(u8"%s", time.toStdString().c_str());
    ImGui::Text(u8"%s", title.toStdString().c_str());


    for (int i = timetable.start_station_idx; i < timetable.stations.size(); ++i)
    {
        if (!timetable.stations[i].is_visible)
        {
            continue;
        }

        const int NAME_SIZE = 15;

        QString striped_name = timetable.stations[i].name;

        if (striped_name.length() > NAME_SIZE)
        {
            striped_name = striped_name.left(NAME_SIZE - 1) + ".";
        }

        QString station_info = QString("%1 %2 %3 %4 %5")
                                   .arg(striped_name.leftJustified(NAME_SIZE))
                                   .arg(timetable.stations[i].arr_time, 5)
                                   .arg(timetable.stations[i].dep_time, 5)
                                   .arg(timetable.stations[i].fact_arr_time, 10)
                                   .arg(timetable.stations[i].fact_dep_time, 10);

        if (i < timetable.stations.size() - 1)
        {
            station_info += "\n";
        }

        ImVec4 textColor = params->hud_timetable_future;

        if (timetable.stations[i].arr_delay || timetable.stations[i].dep_delay)
        {
            textColor = params->hud_timetable_delay;
        }
        else
        {
            if (i < timetable.curr_station_idx)
            {
                textColor = params->hud_timetable_past;
            }
            else
            {
                textColor = params->hud_timetable_future;
            }
        }

        if (i == timetable.curr_station_idx)
        {
            textColor = params->hud_timetable_current;
        }

        ImGui::PushStyleColor(ImGuiCol_Text, textColor);
        ImGui::Text(u8"%s", station_info.toStdString().c_str());
        ImGui::PopStyleColor();
    }

    ImGui::End();
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MyGui::check_date_time() const
{
    params->msec = 0;

    if (params->sec > 59)
    {
        ++params->minute;
        params->sec = 0;
    }
    else if (params->sec < 0)
    {
        --params->minute;
        params->sec = 59;
    }

    if (params->minute > 59)
    {
        ++params->hour;
        params->minute = 0;
    }
    else if (params->minute < 0)
    {
        --params->hour;
        params->minute = 59;
    }

    if (params->hour > 23)
    {
        ++params->day;
        params->hour = 0;
    }
    else if (params->hour < 0)
    {
        --params->day;
        params->hour = 23;
    }

    if (params->day > (server_date_t::isLeapYear(params->year) ?
                           days_in_month_leap[std::clamp(params->month, int16_t(1), int16_t(12)) - 1] :
                           days_in_month_nleap[std::clamp(params->month, int16_t(1), int16_t(12)) - 1]))
    {
        ++params->month;
        params->day = 1;
    }
    else if (params->day < 1)
    {
        --params->month;
        params->day = (server_date_t::isLeapYear(params->year) ?
                           days_in_month_leap[std::clamp(params->month, int16_t(1), int16_t(12)) - 1] :
                           days_in_month_nleap[std::clamp(params->month, int16_t(1), int16_t(12)) - 1]);
    }

    if (params->month > 12)
    {
        ++params->year;
        params->month = 1;
    }
    else if (params->month < 1)
    {
        --params->year;
        params->month = 12;
    }
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MyGui::showControlTooltip() const
{
    const ControlTooltip &tip = getControlTooltip();

    if (!tip.is_active)
    {
        return;
    }

    const float pad = 12.0f;
    const ImVec2 pos(tip.x + pad, tip.y + pad);

    ImGui::SetNextWindowPos(pos, ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(0.85f);

    const int flags = ImGuiWindowFlags_NoTitleBar |
                      ImGuiWindowFlags_NoResize |
                      ImGuiWindowFlags_NoMove |
                      ImGuiWindowFlags_NoCollapse |
                      ImGuiWindowFlags_AlwaysAutoResize |
                      ImGuiWindowFlags_NoSavedSettings |
                      ImGuiWindowFlags_NoNav |
                      ImGuiWindowFlags_NoFocusOnAppearing;

    if (ImGui::Begin("##cab_tooltip", nullptr, flags))
    {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.85f, 0.4f, 1.0f));
        ImGui::TextUnformatted(tip.title.toStdString().c_str());
        ImGui::PopStyleColor();

        if (!tip.description.isEmpty())
        {
            ImGui::TextDisabled("%s", tip.description.toStdString().c_str());
        }
    }

    ImGui::End();
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
float MyGui::hudTopOffset() const
{
    // Отступ постоянный: резервируем место под баннеры статуса управления и
    // статистику, даже если они сейчас не отображаются
    float top = 0.0f;

    const char *text_no_controlled = "Нажмите Enter для управления данной ПЕ";
    const float h_no_controlled = ImGui::CalcTextSize(text_no_controlled).y + 20.0f;
    if (h_no_controlled > top)
        top = h_no_controlled;

    if (params->vehicles_handler)
    {
        VehicleExterior* cur = params->vehicles_handler->getCurrentVehicle();
        if (cur)
        {
            std::string msg = QString("Нажмите Enter для управления из кабины %1")
                                  .arg(cur->current_cabine_idx + 1).toStdString();
            const float h_cabine = ImGui::CalcTextSize(msg.c_str()).y + 20.0f;
            if (h_cabine > top)
                top = h_cabine;
        }
    }

    if (params->statistics_handler)
    {
        QString text = QString("Device: %1 ").arg(params->physicalDeviceName);
        text += QString("FPS:%1 (lowest:%2)")
                    .arg(params->statistics_handler->getAverageFPS(), 6, 'f', 1)
                    .arg(params->statistics_handler->getLowestFPS(), 6, 'f', 1);
        const float h_statistics = ImGui::CalcTextSize(text.toStdString().c_str()).y + 20.0f;
        if (h_statistics > top)
            top = h_statistics;
    }

    return (top > 0.0f) ? top + 2.0f : 8.0f;
}
