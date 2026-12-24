#ifndef MY_GUI_H
#define MY_GUI_H

// Цвета карточек HUD (ImVec4) - статические константы MyGui: определение
// должно быть видно в заголовке, чтобы по нему вычислялись размеры класса.
#include <vsgImGui/imgui.h>
#include <vsgImGui/Texture.h>

#include <vsg/commands/Command.h>
#include <vsg/core/Inherit.h>
#include <vsg/core/Object.h>
#include <vsg/core/ref_ptr.h>
#include <vsg/core/observer_ptr.h>
#include <QString>
#include <QTimer>
#include <vector>

#include <TrainsListWidget.h>
#include <TrainProfileHintWidget.h>

struct simulator_time_t;
class NewSkybox;
class Skybox;
class Sun;
class VehiclesHandler;
class UpdateViewerHandler;
class UpdateStatisticsHandler;
class UpdateControlToServerHandler;
class TcpClient;
class TrafficLightsHandler;
class StationsHandler;
class TrainLabelsHandler;

struct GUIParams final : public vsg::Inherit<vsg::Object, GUIParams>
{
    GUIParams() {}

    vsg::observer_ptr<vsg::Viewer> viewer;
    simulator_time_t* sim_time = nullptr;
    int speed_factor = 1;

    // Skybox *skybox = nullptr;
    NewSkybox* new_skybox = nullptr;  // Owned by RouteViewer
    VehiclesHandler *vehicles_handler = nullptr;
    UpdateViewerHandler *viewer_handler = nullptr;
    UpdateStatisticsHandler *statistics_handler = nullptr;
    UpdateControlToServerHandler *controls_handler = nullptr;
    TrafficLightsHandler *traffic_lights_handler = nullptr;
    StationsHandler *stations_handler = nullptr;
    TrainLabelsHandler *train_labels_handler = nullptr;
    TcpClient *tcp_client = nullptr;

    vsg::ref_ptr<Sun> sun;

    double latitude = 47.2;
    double longitude = 39.7;

    int use_server_time = true;
    int16_t year = 2000;
    int16_t month = 1;
    int16_t day = 1;
    int16_t hour = 0;
    int16_t minute = 0;
    int16_t sec = 0;
    int16_t msec = 0;

    bool prev_Esc = false;
    bool is_show_quit_dialog = false;

    bool prev_F11 = false;
    bool is_show_statistics = false;

    bool prev_F10 = false;
    // Окно «Light settings» по умолчанию скрыто (F10 - показать/скрыть),
    // чтобы при старте не было наложения технических окон на кабину.
    bool is_show_settings = false;

    bool prev_F9 = false;
    bool is_show_debug_msg = false;

    bool prev_F8 = false;
    bool is_show_trane_rename_dialog = false;

    bool prev_F7 = false;
    bool is_show_HUD = false;

    // --- Подсказка курсанта «холодного» запуска (ТУ10) ---
    // H - включить/выключить подсказку; F1 - то же.
    // Содержимое берётся из аналоговых сигналов ПЕ 226..233 (см. tu10-head.h).
    bool prev_Hint = false;         // фронт клавиши подсказки (H)
    bool prev_F1_hint = false;      // фронт клавиши подсказки (F1)
    bool is_show_startup_hint = false;
    bool is_show_tablet = false;
    int tablet_tab = 0;
    bool prev_Tab_tablet = false;
    bool tablet_minimized = true;
    int tablet_power_state = 0; // 0 OFF, 1 BOOTING, 2 ON
    double tablet_boot_started = 0.0;

    // Камера из кабины (F1/F2) либо управление ПЕ с кабины (Enter).
    // HUD «холодного» запуска показывается только в кабине и только после
    // завершения загрузки маршрута/сценария (loading_screen == false).
    bool is_in_cabina = false;

    /// Флаги видимости виджетов HUD
    bool hud_show_profile = true;
    bool hud_show_timetable = true;
    bool hud_show_trains_list = true;
    bool hud_show_stations = true;
    bool hud_show_train_labels = true;

    bool is_no_controlled = false;

    bool is_no_cabine_control = false;

    /// Дальность профиля пути назад/вперёд от середины поезда, м (запрос к серверу)
    double train_profile_backward = 4000.0;
    double train_profile_forward = 4000.0;

    /// Цвета виджетов интерфейса (HUD), RGBA в диапазоне 0.0 - 1.0
    ImVec4 hud_background = ImVec4(0.0f, 0.0f, 0.0f, 0.8f);
    ImVec4 hud_text = ImVec4(1.0f, 1.0f, 1.0f, 1.0f);
    ImVec4 hud_button_off = ImVec4(1.0f, 0.75f, 0.75f, 0.8f);
    ImVec4 hud_button_on = ImVec4(0.75f, 1.0f, 0.75f, 0.8f);
    ImVec4 hud_button_hovered = ImVec4(1.0f, 1.0f, 0.75f, 0.8f);
    ImVec4 hud_button_inactive = ImVec4(0.3f, 0.3f, 0.3f, 0.8f);
    ImVec4 hud_button_inactive_text = ImVec4(0.5f, 0.5f, 0.5f, 1.0f);

    // Цвета выделения поездов и предупреждений
    ImVec4 hud_current_train = ImVec4(1.0f, 1.0f, 0.0f, 1.0f);
    ImVec4 hud_controlled_train = ImVec4(0.0f, 1.0f, 0.0f, 1.0f);
    ImVec4 hud_warning_text = ImVec4(1.0f, 0.0f, 0.0f, 1.0f);

    // Цвета строк графика
    ImVec4 hud_timetable_delay = ImVec4(1.0f, 0.5f, 0.31f, 1.0f);
    ImVec4 hud_timetable_past = ImVec4(0.0f, 0.5f, 0.0f, 1.0f);
    ImVec4 hud_timetable_current = ImVec4(1.0f, 1.0f, 0.0f, 1.0f);
    ImVec4 hud_timetable_future = ImVec4(0.5f, 0.5f, 0.5f, 1.0f);

    // Цвета виджета профиля пути (RGBA, 0.0 - 1.0)
    ImVec4 hud_train_profile_grid = ImVec4(0.353f, 0.353f, 0.353f, 0.588f);
    ImVec4 hud_train_profile_grid_label = ImVec4(0.745f, 0.745f, 0.745f, 0.863f);
    ImVec4 hud_train_profile_baseline = ImVec4(0.502f, 0.502f, 0.502f, 1.0f);
    ImVec4 hud_train_profile_curve = ImVec4(0.0f, 0.4f, 0.8f, 1.0f);
    ImVec4 hud_train_profile_uncontrolled = ImVec4(0.251f, 0.502f, 0.0f, 1.0f);
    ImVec4 hud_train_profile_current = ImVec4(0.753f, 0.753f, 0.0f, 1.0f);
    ImVec4 hud_train_profile_controlled = ImVec4(0.753f, 0.251f, 0.251f, 1.0f);
    ImVec4 hud_train_profile_station_text = ImVec4(0.0f, 0.784f, 1.0f, 1.0f);
    ImVec4 hud_train_profile_signal_body = ImVec4(0.863f, 0.863f, 0.863f, 1.0f);
    ImVec4 hud_train_profile_signal_letter = ImVec4(1.0f, 1.0f, 1.0f, 1.0f);
    ImVec4 hud_train_profile_speed_limit_border = ImVec4(0.353f, 0.353f, 0.353f, 0.588f);
    ImVec4 hud_train_profile_speed_limit_fill = ImVec4(0.353f, 0.353f, 0.353f, 0.157f);
    ImVec4 hud_train_profile_speed_limit_text = ImVec4(1.0f, 0.0f, 0.0f, 1.0f);
    ImVec4 hud_train_profile_speed_limit_bg = ImVec4(1.0f, 1.0f, 1.0f, 1.0f);

    QString status = "";
    QString physicalDeviceName = "";
    QString scenario_name = "";

    // Время старта экрана загрузки (секунды steady_clock).
    // Используется для равномерного заполнения полосы прогресса ровно за 10 секунд.
    double loading_started_at_sec = -1.0;

    /// Идёт загрузка: вместо HUD показывается экран загрузки
    bool loading_screen = false;
    /// Загрузочный экран запуска viewer, включая время затухания.
    bool session_loading = true;
    double session_loading_started_at_sec = -1.0;
    /// Момент, когда сцена готова и можно довести полосу до 100%.
    double session_loading_complete_started_at_sec = -1.0;
    double session_loading_fade_started_at_sec = -1.0;
};

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
class MyGui final : public vsg::Inherit<vsg::Command, MyGui>
{
public:
    MyGui(vsg::ref_ptr<GUIParams> in_params, vsg::ref_ptr<vsg::Options> options = {});

    void compile(vsg::Context& context) override;

    void record(vsg::CommandBuffer& cb) const override;

private:
    vsg::ref_ptr<GUIParams> params;

    mutable TrainsListWidget *_trains_list_widget = nullptr;

    mutable TrainsListWidgetParams _trains_list_params;

    mutable TrainProfileHintWidget *_train_profile_widget = nullptr;

    mutable TrainProfileHintWidgetParams _train_profile_params;

    // Вспомогательные данные «холодного» запуска. Хранятся в классе, чтобы
    // не создавать в MyGui.cpp собственных функций с параметрами-контейнерами:
    // этот файл собирается с предкомпилированным заголовком vsgImGui, после
    // которого объявление вида f(const std::vector<float>&, int) ломается
    // (подстановка служебного ключевого слова из stddef.h).
    mutable std::vector<float> _startup_signals;
    mutable bool _is_startup_vehicle = false;

    /// Прочитать сигналы текущей ПЕ и определить, что это ТУ10 с сигналами запуска
    void updateStartupSignals() const;

    /// Сигнал ТУ10 по индексу (0.0, если данных нет)
    float startupSignal(int id) const;

    // --- Оформление карточек HUD в стиле лаунчера MAGISTRAL ---
    // (см. deploy\themes\rrs-modern.qss). Цвета и радиус скругления - члены
    // класса: в этом файле нельзя объявлять свободные функции с параметрами-
    // контейнерами (vsgImGui + предкомпилированный <vector>), а свободные
    // константы ImVec4 нужны выше по файлу.

    /// Глубокий графитовый полупрозрачный фон карточки
    static const ImVec4 _hud_card_bg;
    /// Тонкая светлая обводка карточки
    static const ImVec4 _hud_card_border;
    /// Фирменный красный MAGISTRAL (#E2231A): активный шаг, прогресс, метки
    static const ImVec4 _hud_accent;
    /// Приглушённый зелёный выполненных шагов (в тон #98A2B3/#E6E9EF)
    static const ImVec4 _hud_done;
    /// Основной текст #E6E9EF
    static const ImVec4 _hud_text;
    /// Приглушённый текст #98A2B3
    static const ImVec4 _hud_dim;
    /// Фон "пилюль"/бейджей и разделителей (немного светлее карточки)
    static const ImVec4 _hud_pill_bg;

    /// Радиус скругления карточек и бейджей
    static constexpr float _hud_radius = 10.0f;

    /// Начать карточку в стиле MAGISTRAL: цвет текста/границ/рамки/отступы.
    /// Возвращает true, если окно не свёрнуто (для ImGui::Begin).
    bool beginHudCard(const char *id, const ImGuiWindowFlags flags) const;

    /// Закончить карточку и снять стили, наложенные beginHudCard()
    void endHudCard() const;

    /// Бейдж горячей клавиши: рамка + моноширинный текст [ Shift+7 ]
    void hotkeyBadge(const char *key) const;

    float font_size = 20.0f;

    void showStatus() const;

    void showLoadingScreen() const;
    void showSessionLoadingScreen(const uint32_t device_id) const;

    void showQuitDialog() const;

    void showStatistics() const;

    void showSettings() const;

    void showDebugMsg() const;

    void showNoControlled() const;

    void showNoCabineControl() const;

    void showTrainRenameDialog() const;

    void showPauseState() const;

    void showHUD() const;

    void showTimetable() const;

    /// Плавающая карточка телеметрии ТУ10 внизу экрана (этап запуска,
    /// обороты, ГР/ТМ, КЛУБ-У, ЭПК, горячая клавиша подсказки)
    void showStartupStatusLine() const;

    /// Карточка чек-листа «Подготовка ТУ10 к рейсу» в правом верхнем углу (H / F1)
    void showStartupHint() const;

    /// Целевое состояние и текущий прогресс плавного появления планшета.
    mutable bool tablet_anim_target = false;
    mutable float tablet_anim_t = 0.0f;
    mutable double device_animation_time = -1.0;

    static vsg::ref_ptr<vsg::Data> tabletSpriteImage();
    mutable vsg::ref_ptr<vsgImGui::Texture> _tablet_texture;
    mutable uint32_t _tablet_texture_device = UINT32_MAX;
    static vsg::ref_ptr<vsg::Data> tabletLogoImage();
    mutable vsg::ref_ptr<vsgImGui::Texture> _tablet_logo_texture;
    mutable uint32_t _tablet_logo_texture_device = UINT32_MAX;
    static vsg::ref_ptr<vsg::Data> deviceBadgeIconImage(const char *filename);
    mutable vsg::ref_ptr<vsgImGui::Texture> _tablet_badge_icon;
    mutable uint32_t _tablet_badge_icon_device = UINT32_MAX;
    void showServiceTablet(const uint32_t device_id) const;
    void showTabletBadge(const uint32_t device_id) const;
    /// Обновить прогресс анимаций устройств по времени steady_clock.
    void updateDeviceAnimations(const double now_sec) const;
    float hudTopOffset() const;

    void printObject(const vsg::ref_ptr<vsg::Object>& object) const;

    void check_date_time() const;

    void showControlTooltip() const;
};

#endif // MY_GUI_H
