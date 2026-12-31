#ifndef     TU10_HEAD_H
#define     TU10_HEAD_H

#include    "vehicle.h"
#include    "tu10-diesel.h"

class CoilALSN;
class SpeedMap;
class BrakeCrane;
class LocoCrane;

//------------------------------------------------------------------------------
// ID сигналов обратной связи (feedback_signals).
// Индексы совпадают с <SignalID> в XML-анимациях
// RRS/data/animations/tu10/*.xml
//------------------------------------------------------------------------------
enum FeedbackSignalId
{
    FS_SPEED        = 0,    // скорость (для спидометра и колёс)
    FS_REVERSOR     = 1,    // положение реверсора: -1, 0, +1
    FS_THROTTLE     = 2,    // положение контроллера: -1..+1
                            // (отрицательное - зона торможения/рекуперации)
    FS_BRAKE        = 3,    // тормоз: 0..1
    FS_DIESEL_RPM   = 4,    // обороты дизеля: 0..1 (нормализовано)
    FS_MAIN_RES     = 5,    // напорная магистраль: 0..1 (0..1.0 МПа)
    FS_BRAKE_LINE   = 6,    // тормозная магистраль: 0..1 (0..1.0 МПа)
    FS_BRAKE_CYL    = 7,    // тормозные цилиндры: 0..1 (0..0.4 МПа)
    FS_CURRENT      = 8,    // тахометр (вместо амперметра): 0..1 (0..2150 об/мин)
    FS_KRAN_MAIN    = 9,    // кран машиниста (395): 0..1 (5 положений)
    FS_KRAN_LOCO    = 10,   // кран 254 (вспомогательный тормоз): 0..1 (0 - отпуск, 1.0 - полное)
    FS_MASS         = 11,   // ключ «Масса»
    FS_ESUD         = 12,   // АВ «ЭСУД»
    FS_PRIB_PANEL   = 13,   // АВ «Приборная панель»
    FS_CONTROL      = 14,   // тумблер «Управление»
    FS_START_BTN    = 15,   // кнопка «Пуск»
    FS_STOP_BTN     = 16,   // кнопка «Стоп»
    FS_DIAG_BTN     = 17,   // кнопка «Диагностика»
    FS_ER_PRESSURE  = 18,   // уравнительный резервуар крана 395: 0..1 (0..1.0 МПа)
    FS_EPK_TOGGLE   = 19,   // тумблер ЭПК
    FS_KLUB_TOGGLE  = 20,   // питание КЛУБ-У
    FS_RB_BTN       = 21,   // кнопка РБ
    FS_AZV_1        = 22,
    FS_AZV_2        = 23,
    FS_AZV_3        = 24,
    FS_AZV_4        = 25,
    FS_AZV_5        = 26,
    FS_AZV_6        = 27,
    FS_AZV_7        = 28,
    FS_AZV_8        = 29,
    FS_AZV_9        = 30,
    FS_AZV_10       = 31,
    FS_AZV_11       = 32,
    FS_AZV_12       = 33,
    FS_AZV_13       = 34,
    FS_AZV_14       = 35,
    FS_AZV_15       = 36,
    FS_AZV_16       = 37,
    FS_RUN_CONTROLS_END = 38
};

//------------------------------------------------------------------------------
// Индексы звуков в массиве analogSignal для tu10/sounds.xml.
// Смотреть SignalID в deploy/data/sounds/tu10/sounds.xml.
//------------------------------------------------------------------------------
enum SoundSignalId
{
    SS_POWER_ON      = 600,    // АКБ «Масса» и тумблеры управления
    SS_ESUD_RELAY    = 601,    // реле ЭСУД (самотест)
    SS_DIZEL_START   = 602,    // пуск дизеля (стартер)
    SS_DIZEL_RUN     = 603,    // работающий дизель
    SS_COMPRESSOR    = 604,    // компрессор
    SS_PRODUVKA      = 605,    // продувка тормозной магистрали
    SS_KRAN395_CLICK = 606,    // кран 395 - щелчок
    SS_KRAN395_VYP   = 607,    // кран 395 - выпуск
    SS_KRAN395_VPU   = 608,    // кран 395 - наполнение
    SS_KRAN395_EMERG = 609,    // кран 395 - экстренное
    SS_KRAN254_CLICK = 610,    // кран 254 - щелчок
    SS_KRAN254_VYP   = 611,    // кран 254 - выпуск
    SS_KRAN254_VPU   = 612,    // кран 254 - наполнение
    SS_EPK_WHISTLE   = 613,    // свисток ЭПК
    SS_KLUB_KEY      = 614,    // кнопка клавиатуры КЛУБ-У
    SS_KLUB_ON       = 615,    // включение КЛУБ-У
    SS_SAND          = 616,    // песочница
    SS_RELAY         = 617,    // реле/контактор
    SS_AZV_CLICK     = 618,    // щелчок свободных АЗВ
    SS_SIGNALS_NUM   = 619     // верхняя граница массива аналоговых сигналов
};

//------------------------------------------------------------------------------
// Технологическая последовательность приёмки ТУ10 (индексы этапов «холодного»
// запуска). Дублируется в viewer (MyGui.cpp), порядок обязан совпадать:
//   0 АБ «Масса»          1 АВ «ЭСУД» и «Приборная панель»   2 «Управление»
//   3 пуск дизеля         4 ХХ и ГР ~8 атм
//   5 зарядка ТМ + отпуск крана 254                          6 КЛУБ-У и ЭПК
//   7 РБ (бдительность)   8 КЛУБ-У: ввод характеристик «Л» + «ВК»
//   9 движение: реверс (W/S) и контроллер машиниста (A - тяга Ход 1..3,
//     D - сброс и зона торможения Тормоз 1..3, X или двойное A/D - быстрый 0)
//
// Этап 8 (настройка КЛУБ-У для одиночного тепловоза резервом) засчитывается
// только по факту подтверждения ввода кнопкой «ВК» с 0 осей, 0 вагонов и
// массой состава 0 т (см. Tu10Head::klubSetupDone).
//
// Реверсор отдельным этапом не является: при «холодном» запуске он уже стоит
// в «0» (нейтраль), а пуск дизеля дополнительно блокируется, если реверсор
// не в нейтрали (см. Tu10Head::dieselStartBlockReason).
//------------------------------------------------------------------------------
enum Tu10StartupStep
{
    TU10_STEP_POWER      = 0,   // АБ «Масса»
    TU10_STEP_INSTR      = 1,   // АВ «ЭСУД» и «Приборная панель»
    TU10_STEP_CONTROL    = 2,   // тумблер «Управление»
    TU10_STEP_START      = 3,   // пуск дизеля
    TU10_STEP_IDLE       = 4,   // ХХ, давление масла, ГР ~8 атм
    TU10_STEP_BRAKES     = 5,   // зарядка ТМ (395), отпуск 254
    TU10_STEP_KLUB_EPK   = 6,   // КЛУБ-У и ЭПК
    TU10_STEP_VIGILANCE  = 7,   // РБ - подтверждение бдительности
    TU10_STEP_KLUB_SETUP = 8,   // поездные характеристики КЛУБ-У («Л», «ВК»)
    TU10_STEP_MOTION     = 9,   // реверс по ходу и контроллер
    TU10_STEPS_NUM       = 10
};

//------------------------------------------------------------------------------
// Индексы сигналов рации ДСП в массиве analogSignal (после сигналов КЛУБ-У).
// Читает viewer (MyGui.cpp) для плавающей карточки рации.
//------------------------------------------------------------------------------
enum RadioSignalId
{
    RS_RADIO_INIT      = 0,     // рация готова (файлы deploy\ai доступны)
    RS_RADIO_STATE     = 1,     // статус: 0 IDLE, 1 RECORDING, 2 PROCESSING, 3 SPEAKING
    RS_RADIO_DSP_OK    = 2,     // ДСП выдал разрешение (dsp_cleared)
    RS_RADIO_REPLY_ID  = 3,     // номер последнего ответа ДСП
    RS_RADIO_ERROR     = 4,     // сервис не смог распознать/ответить
    RS_RADIO_LEVEL     = 5,     // уровень «эфира» (передача/ответ), 0..1
    FS_RADIO_END       = 242    // граница массива: 236..241 - сигналы рации
};

//------------------------------------------------------------------------------
// Р“РѕР»РѕРІРЅРѕР№ РІР°РіРѕРЅ РўРЈ10
//------------------------------------------------------------------------------
class Tu10Head : public Vehicle
{
    Q_OBJECT

public:

    Tu10Head(QObject *parent = nullptr);

    virtual ~Tu10Head();

    virtual void initialization() override;
    virtual void loadConfig(QString cfg_path) override;
    virtual void process(const simulator_time_t &t, const double &dt) override;

protected:

    Tu10Diesel  *diesel = nullptr;

    virtual void stepKeysControl(double t, double dt);
    virtual void stepCabControls(double dt);

    /// Задать положение крана машиниста 395 (0-I ... 6-VI)
    void setKran395(int pos);

    /// Полное название позиции крана 395 (напр. "II (Поездное)")
    static QString kran395PosName(int pos);

    /// Полное название позиции крана 254 (напр. "II (Поездная 1,3)")
    static QString kran254PosName(int pos);

    /// Задать ступень крана вспомогательного тормоза 254 (0 - отпуск ... 4 - полное)
    void setKran254(int pos);
    virtual void applyTraction(const double &dt);
    virtual void stepPneumatics(const double &t, const double &dt);

    // --- Контроллер машиниста: зоны тяги и торможения ---
    /// Шаг позиций КМ по клавишам A (к тяге), D (к торможению), X (быстрый 0)
    void stepControllerKeys(const double &dt);
    /// Плавное движение рукоятки, набор/сброс тяги и гидродинамического тормоза
    void stepController(const double &dt);
    /// Сбросить контроллер в нейтраль (без выбега: с плавным сбросом тяги)
    void resetController(const QString &reason);
    /// Тяга разрешена: дизель работает, тумблер «Управление», реверсор не 0,
    /// нет срыва ЭПК/экстренного торможения и не включён пневматический тормоз
    bool tractionPermitted() const;
    /// Положение рукоятки КМ для анимации: -1 (Т-макс) ... 0 ... +1 (тяга-макс)
    double controllerHandlePos() const;
    /// Название позиции КМ для журнала и подсказок
    QString controllerPosName() const;

    virtual double mainResist(const double &velocity) override;
    virtual double wheelrailFriction(const double &velocity) override;

    // --- РЎРѕСЃС‚РѕСЏРЅРёРµ СѓРїСЂР°РІР»РµРЅРёСЏ ---
    int     direction       = 0;        // реверсор: -1 назад, 0 нейтраль, +1 вперёд
    bool    prev_R          = false;
    double  brake           = 0.0;      // пневматический тормоз: 0..1 (давление в ТЦ)
    double  brake_rate      = 0.5;
    double  brake_force_max = 12000.0;

    // --- Контроллер машиниста (КМ): шкала 3+3+0 ---
    //   thrust > 0 - зона тяги «ХОД», позиции Х1..Х3 (35 / 70 / 100%);
    //   thrust = 0 - нейтраль (тяга и торможение отключены);
    //   thrust < 0 - зона торможения «ТОРМОЗ», позиции Т1..Т3 (35 / 70 / 100%).
    // thrust - плавная (анимируемая) координата рукоятки в -1..+1, а
    // km_thrust_pos / km_brake_pos - фактическая позиция с фиксацией.
    double  thrust          = 0.0;      // координата рукоятки КМ: -1..+1
    double  km_pos_step     = 1.0;      // шаг позиции: одно нажатие - одна позиция
    int     km_thrust_pos   = 0;        // позиция тяги 0..KM_THRUST_STEPS
    int     km_brake_pos    = 0;        // позиция торможения 0..KM_BRAKE_STEPS
    double  km_move_rate    = 3.2;      // скорость перекладки рукоятки, поз./с
    double  km_settle_rest  = 0.0;      // резерв (автоповтор шага отключён)
    double  km_since_edge   = 99.0;     // время с прошлого нажатия A/D (двойное - X)
    double  traction_level  = 0.0;      // плавно набранная тяга: 0..1
    double  ed_brake_level  = 0.0;      // плавно набранное гидродинамическое торможение
    bool    prev_km_A       = false;    // фронты клавиш контроллера
    bool    prev_km_D       = false;
    bool    prev_km_X       = false;
    bool    prev_km_W       = false;
    bool    prev_km_S       = false;
    // Последняя причина сброса тяги (для журнала и HUD)
    QString km_block_reason;

    // --- Тяга ---
    // Тяговое усилие растёт пропорционально позиции контроллера, ограничено
    // сцеплением (62,7 кН при трогании, мю = 0,33) и мощностью дизеля
    // (230 л.с. = 169 кВт, F <= P / v) с учётом КПД гидропередачи.
    double  gear_ratio         = 15.0;
    double  gear_efficiency    = 0.85;
    double  max_traction_force = 62700.0;   // 62,7 кН по инструкции (мю = 0,33)
    double  traction_rate      = 0.9;       // темп набора/сброса тяги, 1/с
    double  ed_brake_rate      = 0.45;      // темп ввода/вывода рекуперации, 1/с
    double  ed_brake_force_max = 45000.0;   // 45 кН - максимум гидродинамического тормоза
    double  ed_brake_min_speed = 2.8;       // ниже 10 км/ч рекуперация неэффективна, м/с

    // --- Пневматика и ток (показания приборов) ---
    // Начальное состояние - "холодный" тепловоз: дизель заглушен, компрессор
    // не работает, воздуха в магистралях нет. Питательная (ГР) и тормозная
    // (ТМ) магистрали заполняются уже в процессе запуска.
    double  main_res_pressure   = 0.0;      // МПа - напорная магистраль
    double  brake_line_pressure = 0.0;      // МПа - тормозная магистраль
    double  brake_cyl_pressure  = 0.00;     // МПа - тормозные цилиндры
    double  traction_current    = 0.0;      // А   - ток ТЭД

    // --- Приборы левого щитка кабины №1 (analogSignal 209..212) ---
    double  gauge_volt_bs       = 0.0;      // В   - напряжение бортовой сети
    double  gauge_oil_ymz       = 0.0;      // МПа - давление масла ЯМЗ
    double  gauge_water_temp    = 20.0;     // °C  - температура воды ЯМЗ
    double  gauge_voith_temp    = 20.0;     // °C  - температура масла ГМП VOITH

    // --- Управление органами кабины (IOController -> control_inputs) ---
    bool    prev_ctrl_km    = false;    // ID 100 - контроллер машиниста (клик - ступень)
    bool    prev_ctrl_rvs   = false;    // ID 101 - реверсор
    bool    prev_ctrl_brake = false;    // ID 102 - кран машиниста (395), клик/колесико
    bool    prev_ctrl_loco  = false;    // ID 103 - кран 254
    bool    cab_start       = false;    // ID 104 - пуск дизеля (кнопка)
    bool    cab_stop        = false;    // ID 105 - стоп дизеля (кнопка)

    // --- Кран машиниста усл. №395 (штатный BrakeCrane395, 7 положений) ---
    // 0-I, 1-II, 2-III, 3-IV, 4-Va, 5-V, 6-VI
    BrakeCrane *brake_crane = nullptr;
    int     kran395_pos     = 0;        // текущее положение рукоятки (0..6), I - зарядка
    int     prev_kran395_pos = 0;       // предыдущее положение крана 395 (для фронтов звука)

    // Кран вспомогательного тормоза №254 (штатная модель LocoCrane254, kvt254):
    // На стоянке перед пуском тепловоз заторможен краном 254 - рукоятка на
    // полном торможении (4 ступень). Перед троганием кран ставится в отпуск.
    int     kran_loco       = 4;        // ступень 0..4 (0 - отпуск, 4 - полное торможение)
    int     prev_kran_loco  = 4;        // предыдущая ступень (для фронтов звука)
    LocoCrane *loco_crane   = nullptr;  // кран 254: 0..4,0 кгс/см2 в ТЦ
    double  brake_cyl_254   = 0.0;      // давление в ТЦ от крана 254, МПа

    bool    prev_Space      = false;
    bool    prev_B          = false;
    bool    prev_G          = false;
    // Антидребезг пошагового переключения крана 395 (одно нажатие = 1 позиция)
    bool    prev_kran395_up    = false;   // Space / ' - шаг вверх (к VI)
    bool    prev_kran395_down  = false;   // ; / - - шаг вниз (к I)
    // Кран 254 с клавиатуры: [ - ступень вниз (к отпуску), ] - вверх (к 4)
    bool    prev_kran254_down  = false;
    bool    prev_kran254_up    = false;

    // --- Панель №4: последовательность пуска по инструкции ---
    // Пока геометрии панели в модели нет, тумблеры включаются с клавиатуры
    // (Shift+7/1/2/3/4/5/6, см. tu10-cabine1.xml).
    bool    mass_on         = false;    // ключ «Масса» (АКБ)
    bool    esud_on         = false;    // АВ «ЭСУД»
    bool    prib_panel_on   = false;    // АВ «Приборная панель»
    bool    control_on      = false;    // тумблер «Управление» (с блокировкой)
    bool    control_latch   = false;    // положение рукоятки «Управление»
    bool    prev_key_7      = false;    // фронты клавиш тумблеров панели №4
    bool    prev_key_1      = false;
    bool    prev_key_2      = false;
    bool    prev_key_3      = false;
    bool    prev_cab_toggle[6] = { false, false, false, false, false, false };
    bool    azv_on[16] = { true, true, true, true, true, true, true, true,
                           true, true, true, true, true, true, true, true };
    bool    prev_azv[16] = { false };
    bool    snd_azv_prev = false;
    bool    azv_click_edge = false;
    bool    cab_epk_click_edge = false;
    bool    cab_klub_click_edge = false;
    bool    cab_rb_button = false;
    bool    cab_diag_button = false;
    bool    cab_start_button = false;
    bool    cab_stop_button = false;
    bool    cab_diag        = false;    // кнопка «Диагностика»
    double  diag_timer      = 0.0;      // самотест ЭСУД, с
    bool    diag_ready      = false;    // лампа диагностики погасла
    double  hint_timer      = 0.0;      // чтобы не спамить в журнал
    double  start_pulse     = 0.0;      // импульс кнопки «Пуск», с
    double  stop_pulse      = 0.0;      // импульс кнопки «Стоп», с
    bool    prev_start_btn  = false;
    bool    prev_stop_btn   = false;
    bool    prev_diag_btn   = false;
    bool    prev_rb_btn     = false;

    // --- Подсказка курсанту: пошаговый статус «холодного» запуска ---
    // Список этапов готовится в buildStartupHint(), номер этапа и его
    // отметка о выполнении читает viewer (HUD и подсказка клавишей H).
    // Этапов 10 (Tu10StartupStep): реверсор не входит - он уже в «0».
    enum { STARTUP_STEPS_NUM = TU10_STEPS_NUM };
    int     startup_step    = 0;        // номер текущего этапа (0..9)
    int     startup_done    = 0;        // битовая маска выполненных этапов
    double  startup_log_t   = 0.0;      // чтобы не спамить сменой этапа в журнал

    /// Пересчитать этап «холодного» запуска (индексы - см. сигналы 230..233)
    void buildStartupHint(const bool diesel_running, const double diesel_rpm);

    /// Запретить пуск дизеля с возвратом причины (пустая строка - пуск разрешён)
    QString dieselStartBlockReason() const;

    /// ТМ заряжена краном 395 и кран 254 отпущен (можно включать ЭПК)
    bool epkLineCharged() const;

    // --- «Холодный» запуск: отслеживаем цепочку для звуков ---
    // prev_* нужны, чтобы щелчки/звуки проигрывались по фронту, а не тикали
    // каждый шаг симуляции.
    bool    prev_mass_on    = false;
    bool    prev_esud_on    = false;
    bool    prev_prib_on    = false;
    bool    prev_control_on = false;
    bool    prev_diag_ready = false;

    // Проверка тормозов: продувка ТМ кнопкой (клавиша G) и щелчки крана 395.
    double  produvka_timer  = 0.0;      // остаток продувки, с

    // Песочница (отключена; тангенты Q/E)
    bool    sand_on         = false;

    // Фронтовая детекция для однократных звуков (см. soundOnce в process())
    bool    snd_power_prev  = false;
    bool    snd_esud_prev   = false;
    bool    snd_start_prev  = false;
    bool    snd_prod_prev   = false;
    bool    snd_254c_prev   = false;
    bool    snd_254vyp_prev = false;
    bool    snd_254vpu_prev = false;
    bool    snd_395c_prev   = false;
    bool    snd_395emg_prev = false;
    bool    snd_klubkey_prev = false;
    bool    snd_klubon_prev = false;

    // Однократные импульсы на звуки (счётчик включений sound_state_t).
    // sound_state_t сам зацикливает счётчик включений 1..3, поэтому
    // достаточно play(true) на один шаг.
    bool    prev_S          = false;
    bool    prev_T          = false;   // T - кран 395 во II (поездное)
    bool    prev_klub_K     = false;   // K - подтверждение бдительности
    bool    prev_klub_J     = false;   // J - РМП (режим П/М)
    bool    prev_klub_I     = false;   // I - ВК (переход с «К» на «Б»)
    bool    prev_klub_U     = false;   // U - К20 (Vдоп 20 км/ч)
    bool    prev_klub_L     = false;   // L - поездные характеристики («Л»)
    bool    prev_klub_D     = false;   // D - ввод параметра («△»)
    bool    prev_klub_H     = false;   // H - номер пути («П»)
    bool    prev_klub_B     = false;   // B - координата («К»)
    bool    prev_klub_Y     = false;   // Y - страница «Ф»
    bool    prev_klub_Enter = false;   // Enter - «ВК»
    bool    prev_klub_X     = false;   // X - предыдущий параметр («▲»)
    bool    prev_klub_P     = false;   // P - направление («ОТМ»)
    bool    prev_klub_Q     = false;   // Q - отмена ограничения («ОС»)
    bool    prev_klub_C     = false;   // C - обнуление параметра («>О<»)
    bool    prev_klub_M     = false;   // M - кассета («И»)
    bool    prev_klub_Bksp  = false;   // Backspace - отмена набора
    bool    prev_klub_Kp0   = false;   // NumPad 0 - отмена набора

    // Путь к конфигу вагона: нужен, чтобы прочитать disel.xml после
    // создания дизеля (loadConfig вызывается раньше initialization).
    QString config_path = "";

    // --- «Холодный» запуск: отладочный быстрый пуск ---
    // По умолчанию выключен (реалистичный запуск по инструкции).
    // Включается в tu10-test.xml: <ColdStart><QuickStartEnabled>1</...>.
    bool    quick_start_enabled = false;

    // Отладка
    double  dbg_timer = 0.0;

    // --- КЛУБ-У ---
    CoilALSN *alsn_coil = nullptr;      // приёмная катушка АЛС
    SpeedMap *speedmap  = nullptr;      // ограничения скорости по маршруту
    double  prev_velocity = 0.0;
    double  cur_acceleration = 0.0;     // м/с^2

    // --- Дисплей БИЛ-УТ: станция, координата, цель ---
    // Восстанавливаются из маршрута сразу после создания устройств и
    // используются в fillKlubSignals вместо статичных заглушек.
    double  klub_cfg_coord  = 0.0;      // железнодорожная координата места
                                        // установки локомотива, м (пикетаж)
    bool    klub_cfg_ready  = false;    // координата прочитана из траектории
    // Название станции - UTF-8: «ВОЛГОДОНСКАЯ» (дефолт для первого перегона)
    QString klub_station    = QString::fromUtf8("\xD0\x92\xD0\x9E\xD0\x9B\xD0\x93\xD0\x9E\xD0\x94\xD0\x9E\xD0\x9D\xD0\xA1\xD0\x9A\xD0\x90\xD0\xAF");
    QString klub_target     = QString::fromUtf8("\xD0\x9D");      // литер ближайшего светофора
    double  klub_target_m   = 5000.0;   // расстояние до цели без АЛС, м

    /// Прочитать координату локомотива и литер ближайшего светофора из маршрута
    void loadKlubRouteInfo();
    /// Текущая железнодорожная координата, м (с учётом введённой поправки)
    double klubRailwayCoord() const;
    /// Расстояние до цели по ходу движения, м (уменьшается при движении)
    double klubTargetDistance() const;

    // --- Рация ДСП (локальный голосовой дежурный) ---
    // Модуль - «мост» между кабиной и Python-сервисом deploy\ai\radio_dsp.py:
    // пишет deploy\ai\radio_state.json и читает deploy\ai\radio_response.json.
    // Обратная связь с HUD - через аналоговые сигналы 236..241 (см.
    // глобальный enum RadioSignalId выше). Текст ответа ДСП и распознанная
    // фраза лежат в deploy\ai\radio_response.json: их читает HUD напрямую.

    /// Строка -> число статуса рации для HUD и JSON (IDLE..SPEAKING)
    static int radioStateCode(const QString &state);

    /// Регулярно обновить deploy\ai\radio_state.json (состояние локомотива
    /// и флаг передачи с тангенты V) и прочитать deploy\ai\radio_response.json.
    void stepRadio(const double &dt);
    /// Записать файл состояния рации
    void writeRadioState();
    /// Записать сигналы рации (236..241) в массив analogSignal для HUD
    void pushRadioSignals();
    /// Прочитать файл команды/статуса от Python-сервиса
    void readRadioCmd();
    /// Каталог deploy\ai (создаётся при первом обращении).
    /// Общий для рации и телеметрии рейса (last_trip.json).
    QString radioAiDir() const;

    // --- Телеметрия рейса для ИИ-инструктора (deploy\ai\last_trip.json) ---
    // Модуль копит события и метрики курсанта (чек-лист, КЛУБ-У, связь с ДСП,
    // срывы ЭПК, превышения скорости, резкие торможения, пробег) и атомарно
    // сохраняет их при движении/смене событий и при выгрузке модуля. Итоговый
    // разбор формирует локальный скрипт deploy\ai\instructor.py.

    /// Шаг сбора телеметрии: вызывается из process() каждый кадр
    void stepTripTelemetry(const double &dt);
    /// Записать deploy\ai\last_trip.json (атомарно)
    void saveTripTelemetry(bool unloading = false);
    /// Сформировать JSON текущей сессии рейса
    QJsonObject tripJson(bool unloading) const;

    /// Прочитать флаг разрешения ДСП (dsp_cleared) прямо из radio_response.json:
    /// файл мог обновиться после последнего чтения модулем.
    bool readRadioDspCleared() const;

    /// Загрузить параметры рейса (целевую дистанцию, станцию, номер поезда,
    /// участок подхода 20 км/ч) из trip_session.json.
    void loadTripSession();

    /// Секунды рейса (симуляционное время с начала сессии)
    double  trip_seconds          = 0.0;
    /// Зафиксирована ли сессия (первое движение или завершённые действия)
    bool    trip_fixed            = false;
    /// Время фиксации сессии (ISO-строка для журнала инструктора)
    QString trip_started_at;
    /// Номера этапов чек-листа были выполнены все (факт за поездку)
    bool    trip_checklist_done   = false;
    /// Маска этапов чек-листа «холодного» пуска (для диагностики)
    int     trip_checklist_mask   = 0;
    /// Шаг чек-листа, на котором завершился рейс (10 - все пройдены)
    int     trip_checklist_step   = 0;
    /// КЛУБ-У был настроен поездными характеристиками («Л» + «ВК»)
    bool    trip_klub_configured  = false;
    /// Разрешение ДСП по рации было получено
    bool    trip_dsp_cleared      = false;
    /// Номер передачи машиниста, на которой получено разрешение ДСП
    int     trip_dsp_reply_id     = 0;

    /// Срывы ЭПК / экстренные торможения (автостоп)
    int     trip_epk_trips        = 0;
    /// Резкие торможения: кран 395 в VI, тормозная сила выше порога
    int     trip_harsh_brakes     = 0;
    /// Резкое погашение скорости (замедление выше порога), без задвоения
    bool    trip_harsh_decel      = false;
    double  trip_harsh_guard      = 0.0;    // пауза между срабатываниями, с
    double  trip_prev_velocity    = 0.0;

    /// Превышения допустимой скорости: количество эпизодов и суммарное время
    int     trip_overspeed_count  = 0;
    bool    trip_overspeed_now    = false;
    double  trip_overspeed_sec    = 0.0;
    double  trip_overspeed_max    = 0.0;    // худшее превышение за эпизод, км/ч

    /// Максимальная скорость и накопленный пробег (м)
    double  trip_max_speed_kmh    = 0.0;
    double  trip_distance_m       = 0.0;
    bool    trip_completed        = false;  // целевая дистанция пройдена и остановка < 0.5 км/ч

    // Параметры рейса из trip_session.json (пишет лаунчер перед запуском симулятора).
    // Значения по умолчанию сохраняют прежнее поведение для старых сценариев.
    double  trip_target_distance_m      = 2500.0;
    double  trip_approach_distance_m    = 800.0;
    double  trip_approach_speed_kmh     = 20.0;
    QString trip_train_number;
    QString trip_departure_station;
    QString trip_arrival_station;
    QString trip_scenario;
    QString trip_loco_id;

    // Превышения ограничения 20 км/ч на участке подхода к станции назначения.
    int     trip_approach_overspeed_count = 0;
    bool    trip_approach_overspeed_now   = false;
    double  trip_approach_overspeed_sec   = 0.0;
    double  trip_approach_overspeed_max   = 0.0;

    /// Периодическая запись last_trip.json, с
    double  trip_save_timer       = 0.0;
    /// Журнал не менялся с момента последней записи (пишем без «шумихи»)
    bool    trip_write_ending     = false;

    /// Время до следующей записи state-файла, с
    double  radio_state_timer = 0.0;
    /// Рация включена вместе с питанием приборов кабины
    bool    radio_init = false;
    /// Тангента Q/E нажата и удерживается (идёт передача)
    bool    radio_ptt_prev = false;
    int     radio_channel = 1; // 1 instructor (Q), 2 DSP (E)
    int     radio_ptt_channel_latched = 1;
    bool    radio_mouse_instructor = false;
    bool    radio_mouse_dsp = false;
    /// Номер передачи машиниста: растёт по фронту нажатия V,
    /// Python-сервис пишет сопровождение по releases.ptt_release_seq.
    int     radio_ptt_seq = 0;
    /// Номер последнего ответа ДСП (reply_id из radio_response.json)
    int     radio_reply_id = 0;
    /// Текст последнего ответа ДСП (для журнала)
    QString radio_dsp_text;
    /// Флаг разрешения ДСП (dsp_cleared)
    bool    radio_dsp_cleared = false;
    /// Сервис ответил ошибкой
    bool    radio_error = false;
    /// Уровень микрофона, 0..1
    double  radio_level = 0.0;
    /// Статус рации из radio_response.json: 0 IDLE, 1 RECORDING, 2 PROCESSING, 3 SPEAKING
    int     radio_state_code = 0;

    // Питание КЛУБ-У (тумблер «Управление» + Масса + ЭСУД): пока не подано,
    // БИЛ погашен, контроль скорости/бдительности/ЭПК не работают, кнопки
    // панели не обрабатываются. Зажигается вместе с control_on.
    bool    klub_powered    = false;
    bool    prev_klub_powered = false;
    double  klub_selftest_rest = 0.0;   // остаток самотеста (прогон ламп) при включении, с

    // Ручной переключатель питания КЛУБ-У (клавиша O, без Shift): инвертируется
    // по фронту, работает в дополнение к тумблеру в кабине (cabValue(109))
    // и тумблеру «Управление» (control_on).
    bool    klub_power_manual = false;
    // Клавиша O обесточила пульт принудительно (даже если «Управление»
    // включено) - нужна для сброса залипшего автостопа.
    bool    klub_power_forced_off = false;
    bool    prev_klub_O     = false;

    // --- ЭПК (электропневматический клапан автостопа) ---
    // Питание ЭПК - только от АБ. Клавиша F (без Shift) - тумблер ЭПК,
    // клавиша C (без Shift) - РБ (подтверждение бдительности / подъём ЭПК).
    bool    epk_on          = false;    // ЭПК включён (лампа/тумблер)
    bool    epk_powered     = false;    // есть питание от АБ (mass_on)
    bool    epk_armed       = false;    // ЭПК взведён (РБ подтверждена)
    double  epk_release_rest = 0.0;     // с: сколько ЭПК ещё удерживает тормоз
    bool    prev_epk_F      = false;
    bool    prev_epk_C      = false;
    bool    prev_epk_rshift = false;    // правый Shift - второе РБ

    // --- Клавиатура и режимы КЛУБ-У (ID 150..175) ---
    bool    prev_klub_keys[26] = {false};
    double  klub_keys_warmup = 2.0;     // прогрев клавиатуры после старта, с
    QString klub_input;                 // набранное на клавиатуре число
    double  klub_coord_offset = 0.0;    // поправка координаты, м
    bool    klub_ind_p        = true;   // индикатор «П» (сигнал 188), поездной
    bool    klub_ind_m        = false;  // индикатор «М» (сигнал 187), маневровый
    bool    klub_cassette     = false;  // кассета (189)
    bool    klub_zapret       = false;  // запрет отпуска (180), ручной
    bool    klub_side         = false;  // боковое направление (185)
    int     klub_limit_offset = 0;      // поправка следующего ограничения
    double  klub_flash_timer  = 0.0;    // проверка ламп, с

    // Ввод поездных характеристик (кнопка «Л», табл. 3.3.2.2).
    //  0 - № машиниста, 1 - № поезда, 2 - длина в осях, 3 - длина в вагонах,
    //  4 - масса поезда (т). Категория поезда выбирается кнопками «+»/«-»
    //  на значении № поезда (0 - пассажирский, 1 - грузовой, 2 - маневровый).
    // Ввод завершается кнопкой «ВК» (или повторным «Л»). Только после «ВК»
    // klub_train_set = true, и характеристики попадают в Vдоп.
    // Сброс при загрузке: одиночный тепловоз резервом (0 осей, 0 вагонов,
    // 0 т прицепного состава), № поезда и табельный № машиниста вводит курсант.
    int     klub_entry        = -1;     // -1 = выкл., 0..4 - номер параметра
    bool    klub_entry_fresh  = true;   // первая цифра заменяет значение
    int     klub_param[5]     = {0, 0, 0, 0, 0};  // № машиниста, № поезда,
                                                  // оси, вагоны, масса (т)
    int     klub_category     = 1;      // категория: 0 пасс., 1 груз., 2 маневр.
    bool    klub_train_set    = false;  // характеристики введены (ВК)
    bool    klub_entry_vk     = false;  // ввод в режиме «Л» подтверждён «ВК»
    bool    klub_param_dirty  = false;  // в режиме «Л» менялось значение
    int     klub_route_number = 0;      // номер пути (кнопка «П»), 0 - не задан

    // Кнопка «К»: ввод поправки координаты.
    //  0 - выкл., 1 - ввод километров, 2 - ввод метров.
    int     klub_coord_mode   = 0;
    QString klub_coord_input;           // набираемые км или м
    bool    klub_coord_fresh  = true;

    // Кнопка «Ф»: кратковременный вывод служебной страницы на БИЛ.
    int     klub_func_page    = 0;      // 0 - нет, 1 - сводка параметров
    double  klub_func_rest    = 0.0;    // счётчик показа страницы, с

    // Запрос отображения индикации в viewer/HUD (сигнал 207).
    int     klub_need_setup   = 0;

    // Сигнал локомотивного светофора БИЛ: 0=К, 1=КЖ, 2=Ж, 3=З, 4=Б
    int     klub_signal       = 4;
    int     klub_prev_signal  = -1;     // для однократной проверки при смене
    int     klub_prev_alsn    = -1;     // предыдущий сигнал АЛС (для «ВК»/«К20»)
    bool    klub_k20          = false;  // кнопка «К20»: Vдоп 20 км/ч
    bool    klub_vk           = false;  // кнопка «ВК»: с «К» на «Б»
    double  klub_v_dop        = 50.0;   // Vдоп для индикации (191)
    double  klub_v_tsel       = 50.0;   // Vцел для индикации (192)

    // Контроль скорости: свисток ЭПК при превышении Vдоп на 1 км/ч
    bool    klub_whistle      = false;
    double  klub_whistle_rest = 0.0;    // остаток до экстренного, с

    // Проверка бдительности (п. 5.4)
    bool    klub_check_active = false;  // идёт проверка (сигнал 186)
    bool    klub_check_single = false;  // однократная (без второго этапа)
    bool    klub_check_horn   = false;  // второй этап: свисток ЭПК
    double  klub_check_rest   = 0.0;    // остаток текущего этапа, с
    double  klub_next_check   = 0.0;    // до следующей периодической, с
    int     klub_band         = -1;     // группа интервалов (2: 30-40, 4: 60-90)
    bool    klub_moving       = false;  // локомотив уже двигался

    // Контроль трогания: 70 с от тяговой позиции до движения (п. 5.3.1)
    double  klub_traction_timer = 0.0;

    // Тормоз
    double  klub_brake           = 0.0;     // автоторможение, 0..1 (доля 0,38 МПа)
    bool    klub_auto_brake      = false;   // КЛУБ держит тормоз
    bool    klub_autostop        = false;   // автостоп до подтверждения клавишей К

    /// Предел скорости по маршруту, но не выше конструкционной, км/ч
    double klubSpeedLimit() const;

    /// Контроль скорости и проверка бдительности
    void stepKlubSafety(double dt);
    /// Начать проверку бдительности (однократную или периодическую)
    void klubStartCheck(bool periodic);
    /// Подтвердить бдительность (РБ / кнопка «К»): снять проверку и автостоп
    /// на стоянке, не разряжая ТМ повторно.
    void confirmVigilance();
    /// Пересчитать питание КЛУБ-У (АБ, «Управление», тумблер пульта, клавиша O)
    void applyKlubPower();
    /// Экстренное торможение через ЭПК (автостоп)
    void klubEmergency(const QString &reason);
    /// Случайный интервал периодических проверок для группы, с
    static double klubRandomInterval(int band);

    /// Клавиатура КЛУБ-У: обработка нажатий (ID 150..175)
    void stepKlubKeys(double dt);

    /// Обработка нажатий клавиатуры для кнопок КЛУБ-У (клавиатурные дубли
    /// физических кнопок пульта БИЛ-УТ: Л, П, К, Ф, цифры, ВК, РБ)
    void stepKlubKeyboard(double dt);

    /// Выполнить команду кнопки КЛУБ-У по ID (150..176)
    void onKlubKey(int id);

    /// Применить введённые поездные характеристики (кнопка «ВК»)
    void klubApplyParams();

    /// Поездные характеристики подтверждены «ВК» как одиночный тепловоз
    /// резервом: № поезда задан, 0 осей, 0 вагонов и 0 т состава.
    bool klubSetupDone() const;

    /// Ограничение Vдоп по введённым характеристикам и категории, км/ч.
    /// 0 - ограничения нет.
    double klubParamSpeedLimit() const;

    /// Проверка тормозов: продувка магистрали (клавиша G)
    void stepBrakeTest(const simulator_time_t &t, double dt);

    /// Заполнить аналоговые сигналы для дисплея КЛУБ-У (club-u-display)
    void fillKlubSignals(std::vector<float> *as, const simulator_time_t &t);

    /// Питание ЭПК и отпуск тормоза по подтверждению бдительности
    void stepEpk(double dt);

    /// Отладочный быстрый пуск по клавише (клавиша X)
    void stepQuickStart(double dt);

    /// Перевести все органы в исходное «холодное» состояние
    void setColdState();
};

#endif // TU10_HEAD_H
