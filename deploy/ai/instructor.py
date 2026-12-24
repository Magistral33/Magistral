# -*- coding: utf-8 -*-
"""Локальный ИИ-инструктор проекта MAGISTRAL.

Скрипт читает итоговую телеметрию рейса (deploy\\ai\\last_trip.json, его пишет
модуль tu10-head.dll), оценивает поездку по железнодорожным критериям, формирует
подробный структурированный разбор (сильные стороны, замечания по безопасности,
рекомендации инструктора) и добавляет запись в журнал профиля курсанта
(deploy\\ai\\profile_history.json: суммарный пробег, число рейсов, средний балл,
ранг).

Оценка: 5 - Отлично, 4 - Хорошо, 3 - Удовлетворительно, 2 - Неудовлетворительно.

Основной движок - мгновенный экспертный разбор на чистом Python (без зависимостей,
100% офлайн, < 0,5 с). Если в системе доступен локальный Ollama или
llama-cpp-python, его текст используется как дополнительное обогащение
(необязательно, с жёстким таймаутом: оценка и метрики от него не зависят).

Запуск:
    python instructor.py                 # разобрать последний рейс
    python instructor.py --trip FILE     # разобрать конкретный JSON
    python instructor.py --quiet         # без вывода в консоль
    python instructor.py --no-llm        # только экспертный движок

Код возврата: 0 - успех, 1 - нет данных, 2 - ошибка чтения/записи.
"""

import argparse
import json
import os
import socket
import sys
import time
import urllib.request
from datetime import datetime

# ---------------------------------------------------------------------------
# Пути: каталог ai рядом с этим скриптом (deploy\ai)
# ---------------------------------------------------------------------------
AI_DIR = os.path.dirname(os.path.abspath(__file__))
LAST_TRIP_PATH = os.path.join(AI_DIR, "last_trip.json")
HISTORY_PATH = os.path.join(AI_DIR, "profile_history.json")
# Последний полный разбор (его показывает карточка «Профиль», даже если рейс
# не попал в журнал - например, накат меньше минимального)
LAST_REPORT_PATH = os.path.join(AI_DIR, "last_report.json")
INSTRUCTOR_LOG = os.path.join(AI_DIR, "instructor.log")
# Метка рейса, который уже разобран: повторный запуск не дублирует запись
PROCESSED_PATH = os.path.join(AI_DIR, "instructor_processed.json")

# ---------------------------------------------------------------------------
# Критерии оценки (по ПТЭ и «Инструкции по эксплуатации КЛУБ-У»).
# Допустимые значения повторяют пороги модуля tu10-head (срыв ЭПК и т.п.).
# ---------------------------------------------------------------------------
# Порог «поездка состоялась»: курсант реально выехал и проехал хотя бы столько
MIN_DISTANCE_M = 30.0
# Технический/пробный запуск: локомотив не сдвинулся с места (пробег < 0,01 км
# и максимальная скорость < 1 км/ч) - не оценивается и не штрафует профиль.
CANCELLED_DISTANCE_M = 10.0
CANCELLED_MAX_SPEED_KMH = 1.0
# Превышение сверх Vдоп, которое считается «осознанным» нарушением (км/ч)
OVERSPEED_SERIOUS_KMH = 10.0
# Суммарное время превышения, после которого оценка не может быть «Отлично»
OVERSPEED_TOLERANCE_SEC = 10.0
# Допустимое число резких торможений для оценки «Отлично»
HARSH_BRAKES_TOLERANCE = 1
# Одно превышение в пределах допуска не допускает оценку «отлично»: ведение
# поезда с превышением Vдоп - уже дисциплинарный факт. Штраф за эпизод + время.
OVERSPEED_STEP_PENALTY = 16.0
OVERSPEED_SEC_PENALTY = 1.0
# Штраф за срыв ЭПК / экстренное торможение (баллы), а каждый следующий
# срыв стоит EPK_REPEAT_PENALTY: в итоге второй срыв - неудовлетворительно.
EPK_FIRST_PENALTY = 22.0
EPK_REPEAT_PENALTY = 30.0
# Ограничение 20 км/ч на участке подхода к станции назначения:
# за каждый эпизод превышения и суммарное время под ограничением.
APPROACH_OVERSPEED_STEP_PENALTY = 16.0
APPROACH_OVERSPEED_SEC_PENALTY = 1.0

# Названия званий для профиля и отчётов инструктора.
RANKS = [
    {"name": "Машинист без класса", "exp": 0},
    {"name": "Машинист 3 класса", "exp": 500},
    {"name": "Машинист 2 класса", "exp": 1500},
    {"name": "Машинист 1 класса", "exp": 3000},
]

GRADE_TITLES = {
    5: "Отлично",
    4: "Хорошо",
    3: "Удовлетворительно",
    2: "Неудовлетворительно",
}


# ---------------------------------------------------------------------------
# Служебные функции
# ---------------------------------------------------------------------------
def log(message):
    r"""Строка в deploy\ai\instructor.log: журнал запусков инструктора."""
    try:
        stamp = datetime.now().strftime("%Y-%m-%d %H:%M:%S")
        with open(INSTRUCTOR_LOG, "a", encoding="utf-8") as f:
            f.write("%s instructor: %s\n" % (stamp, message))
    except OSError:
        pass


def _read_json(path, default):
    try:
        with open(path, "r", encoding="utf-8") as f:
            return json.load(f)
    except (OSError, ValueError):
        return default


def _write_json_atomic(path, data):
    """Атомарная запись: tmp + os.replace, чтобы лаунчер не прочитал половину."""
    tmp = path + ".tmp"
    with open(tmp, "w", encoding="utf-8") as f:
        json.dump(data, f, ensure_ascii=False, indent=2)
        f.flush()
        os.fsync(f.fileno())
    for _ in range(5):
        try:
            os.replace(tmp, path)
            return True
        except OSError:
            time.sleep(0.02)
    # Последний шанс: запись поверх (лаунчер держит файл открытым на Windows)
    try:
        with open(path, "w", encoding="utf-8") as f:
            json.dump(data, f, ensure_ascii=False, indent=2)
        return True
    except OSError:
        return False


def _as_float(value, default=0.0):
    try:
        return float(value)
    except (TypeError, ValueError):
        return default


def _as_int(value, default=0):
    try:
        return int(value)
    except (TypeError, ValueError):
        return default


def _as_bool(value):
    if isinstance(value, bool):
        return value
    if isinstance(value, (int, float)):
        return value != 0
    if isinstance(value, str):
        return value.strip().lower() in ("1", "true", "yes", "да")
    return False


def _flatten_trip(raw):
    """Достать поля рейса: модуль пишет {"trip": {...}}, допускаем и плоский."""
    if not isinstance(raw, dict):
        return None
    if isinstance(raw.get("trip"), dict):
        return raw["trip"]
    if "max_speed_kmh" in raw or "distance_m" in raw:
        return raw
    return None


def _parse_time(text):
    """Дата из ISO-строки (может быть с мс и без) -> datetime или None."""
    if not isinstance(text, str) or not text:
        return None
    cleaned = text.strip().replace("Z", "")
    for fmt in ("%Y-%m-%dT%H:%M:%S.%f", "%Y-%m-%dT%H:%M:%S", "%Y-%m-%d %H:%M:%S"):
        try:
            return datetime.strptime(cleaned[:26], fmt)
        except ValueError:
            continue
    return None


def _fmt_time(text):
    """Человеческая дата записи журнала: «06.12.2026 14:32»."""
    dt = _parse_time(text)
    if dt is None:
        return "—"
    return dt.strftime("%d.%m.%Y %H:%M")


def _fmt_km(distance_m):
    km = _as_float(distance_m) / 1000.0
    if km >= 10.0:
        return "%.1f км" % km
    return "%.2f км" % km


# ---------------------------------------------------------------------------
# Оценка рейса: чистый экспертный движок
# ---------------------------------------------------------------------------
def evaluate_trip(trip):
    """Разобрать рейс.

    Возвращает словарь:
        grade (2..5), grade_title, score (0..100), metrics, strengths,
        warnings, recommendations, summary, complete
    """
    checklist = _as_bool(trip.get("checklist_completed"))
    klub = _as_bool(trip.get("klub_configured"))
    dsp = _as_bool(trip.get("dsp_cleared"))
    epk = _as_int(trip.get("epk_trips"))
    overspeed_count = _as_int(trip.get("overspeed_count"))
    overspeed_sec = _as_float(trip.get("overspeed_sec"))
    overspeed_max = _as_float(trip.get("overspeed_max_kmh"))
    max_speed = _as_float(trip.get("max_speed_kmh"))
    distance_m = _as_float(trip.get("distance_m"))
    harsh = _as_int(trip.get("harsh_brakes"))
    duration = _as_float(trip.get("duration_sec"))
    complete = _as_bool(trip.get("complete", True))
    trip_completed = _as_bool(trip.get("trip_completed"))
    target_distance_m = _as_float(trip.get("target_distance_m"))
    approach_limit = _as_float(trip.get("approach_speed_kmh")) or 20.0
    approach_count = _as_int(trip.get("approach_overspeed_count"))
    approach_sec = _as_float(trip.get("approach_overspeed_sec"))
    approach_max = _as_float(trip.get("approach_overspeed_max_kmh"))

    # Поездка состоялась, если курсант реально вел локомотив
    moved = distance_m >= MIN_DISTANCE_M or max_speed >= 3.0

    strengths, warnings, recommendations = [], [], []

    # --- Базовый счёт: 100 баллов, штрафы по событиям ---
    score = 100.0
    hard_fail = False

    # 1. Чек-лист «холодного» пуска
    if checklist:
        strengths.append("Чек-лист «холодного» пуска пройден полностью: "
                         "порядок приёмки тепловоза ТУ10 соблюдён.")
    else:
        if moved:
            score -= 18
            warnings.append("Чек-лист «холодного» пуска пройден не полностью — "
                            "к приёмке тепловоза приступили до завершения проверок.")
            recommendations.append("Проходите все этапы приёмки по порядку "
                                   "(АБ → ЭСУД и приборы → Управление → пуск → "
                                   "ГР/ТМ → КЛУБ-У и ЭПК → РБ → характеристики → движение).")
        else:
            score -= 10
            warnings.append("Чек-лист «холодного» пуска не завершён: локомотив "
                            "не подготовлен к поездке.")

    # 2. КЛУБ-У и поездные характеристики
    if klub:
        strengths.append("КЛУБ-У настроен: поездные характеристики («Л» + «ВК») "
                         "введены, контроль скорости и бдительности работает.")
    else:
        if moved:
            score -= 20
            warnings.append("КЛУБ-У не настроен поездными характеристиками — "
                            "системы безопасности не контролировали поездку.")
            recommendations.append("Перед выездом вводите характеристики нажатием «Л», "
                                   "проверяйте «0 осей / 0 вагонов» и подтверждайте «ВК».")
        else:
            score -= 8
            warnings.append("КЛУБ-У не настроен: характеристики поезда не введены.")

    # 3. Связь с дежурным по станции
    if dsp:
        strengths.append("Получено разрешение дежурного по станции по радиосвязи — "
                         "порядок начала движения соблюдён.")
    else:
        # Без связи с ДСП трогаться запрещено: оценка не выше «удовлетворительно»
        hard_fail = True
        score -= 18 if moved else 6
        warnings.append("Разрешение дежурного по станции по рации не получено.")
        recommendations.append("Перед троганием удерживайте E (канал ДСП) и запросите "
                               "разрешение у дежурного, дождитесь ответа.")

    # 4. Срывы ЭПК / экстренные торможения
    if epk > 0:
        hard_fail = True
        score -= EPK_FIRST_PENALTY + (epk - 1) * EPK_REPEAT_PENALTY
        warnings.append("Срывы ЭПК / экстренные торможения: %d — прямой риск "
                        "нарушения безопасности движения." % epk)
        recommendations.append("Отслеживайте сигналы локомотивного светофора и "
                               "своевременно подтверждайте бдительность (РБ, клавиша K).")
        # Повторные срывы за рейс - уже неудовлетворительно
        if epk >= 2:
            score = min(score, 45.0)
    else:
        strengths.append("Срывов ЭПК и экстренных торможений за поездку нет.")

    # 5. Превышения допустимой скорости
    # Штраф: за каждый эпизод превышения и суммарное время под Vдоп
    if overspeed_count > 0:
        penalty = OVERSPEED_STEP_PENALTY + overspeed_sec * OVERSPEED_SEC_PENALTY
        if overspeed_max > OVERSPEED_SERIOUS_KMH:
            penalty += 6
        score -= min(30.0, penalty)
        if overspeed_sec > OVERSPEED_TOLERANCE_SEC or overspeed_max > OVERSPEED_SERIOUS_KMH:
            # Длительное управление с превышением Vдоп - нарушение безопасности
            score = min(score, 60.0)
        warnings.append("Превышение допустимой скорости: %d эпизод(ов), суммарно "
                        "%.1f с (максимум +%.1f км/ч сверх Vдоп)."
                        % (overspeed_count, overspeed_sec, overspeed_max))
        recommendations.append("Упреждающе снижайте скорость перед ограничениями: "
                               "свисток ЭПК — уже аварийная ситуация.")
    else:
        strengths.append("Превышений допустимой скорости не зафиксировано.")

    # 5а. Реальное ограничение 20 км/ч на участке подхода к станции
    if approach_count > 0:
        penalty = APPROACH_OVERSPEED_STEP_PENALTY + approach_sec * APPROACH_OVERSPEED_SEC_PENALTY
        if approach_max > OVERSPEED_SERIOUS_KMH:
            penalty += 6.0
        score -= min(30.0, penalty)
        if approach_sec > OVERSPEED_TOLERANCE_SEC or approach_max > OVERSPEED_SERIOUS_KMH:
            score = min(score, 60.0)
        warnings.append("Превышение ограничения %.0f км/ч на участке подхода к "
                        "станции: %d эпизод(ов), суммарно %.1f с, максимум +%.1f км/ч."
                        % (approach_limit, approach_count, approach_sec, approach_max))
        recommendations.append("На подходе к станции заранее снижайте скорость до "
                               "%.0f км/ч: ограничение действует в КЛУБ-У и контролируется "
                               "до полной остановки." % approach_limit)
    elif trip_completed:
        strengths.append("Ограничение %.0f км/ч на участке подхода к станции "
                         "соблюдено." % approach_limit)

    # 6. Плавность торможения
    if harsh > HARSH_BRAKES_TOLERANCE:
        score -= min(18.0, (harsh - HARSH_BRAKES_TOLERANCE) * 7.0)
        warnings.append("Резких торможений: %d (норма — не более %d на рейс)."
                        % (harsh, HARSH_BRAKES_TOLERANCE))
        recommendations.append("Тормозите ступенями, с упреждением; экстренное "
                               "положение крана и высокое замедление — только при угрозе.")
    elif harsh > 0:
        score -= 3
        warnings.append("Отмечено %d резкое торможение — допустимо, но ведите "
                        "поезд плавнее." % harsh)
    else:
        strengths.append("Торможение и остановка выполнены плавно, без резких ступеней.")

    # 7. Освоение локомотива (выполнено ли практическое задание)
    if not moved:
        score -= 15
        warnings.append("Поездка не выполнена: локомотив практически не двигался.")
        recommendations.append("Выполните учебный рейс: трогание, разгон, "
                               "торможение и остановка по заданному месту.")
    else:
        strengths.append("Практическое задание выполнено: пройдено %s, "
                         "максимальная скорость %.1f км/ч."
                         % (_fmt_km(distance_m), max_speed))
    if trip_completed:
        target_text = _fmt_km(target_distance_m) if target_distance_m > 0 else _fmt_km(distance_m)
        arrival = (trip.get("arrival_station") or
                   (trip.get("context") or {}).get("arrival_station") or "станции назначения")
        strengths.append("Полное выполнение маршрутного задания: пройдено %s "
                         "с плавной остановкой на %s."
                         % (target_text, arrival if arrival.startswith("станц") else "станции " + arrival))

    score = max(0.0, min(100.0, score))

    # --- Перевод баллов в оценку 2..5 ---
    if score >= 85:
        grade = 5
    elif score >= 70:
        grade = 4
    elif score >= 50:
        grade = 3
    else:
        grade = 2

    # Грубое нарушения безопасности (срыв ЭПК, отсутствие связи с ДСП) лишает
    # оценки выше «удовлетворительно».
    if hard_fail:
        grade = min(grade, 3)

    # Неудовлетворительно, если рейс не состоялся вовсе
    # Без фактического движения рейс не может быть зачтён выше «неудовлетворительно»,
    # даже если все подготовительные этапы формально выполнены.
    if not moved:
        grade = min(grade, 2)

    summary = _summary_text(grade, trip, moved, strengths, warnings)

    metrics = {
        "checklist": checklist,
        "klub_configured": klub,
        "dsp_cleared": dsp,
        "epk_trips": epk,
        "overspeed_count": overspeed_count,
        "overspeed_sec": round(overspeed_sec, 1),
        "overspeed_max_kmh": round(overspeed_max, 1),
        "target_distance_m": round(target_distance_m, 1),
        "approach_speed_kmh": round(approach_limit, 1),
        "approach_overspeed_count": approach_count,
        "approach_overspeed_sec": round(approach_sec, 1),
        "approach_overspeed_max_kmh": round(approach_max, 1),
        "max_speed_kmh": round(max_speed, 1),
        "distance_m": round(distance_m, 1),
        "harsh_brakes": harsh,
        "duration_sec": round(duration, 1),
        "complete": moved,
        "trip_completed": trip_completed,
    }

    return {
        "grade": grade,
        "grade_title": GRADE_TITLES[grade],
        "score": round(score, 1),
        "metrics": metrics,
        "strengths": strengths,
        "warnings": warnings,
        "recommendations": recommendations,
        "summary": summary,
    }


def is_cancelled_trip(trip):
    """Технический/пробный запуск: поезд вообще не сдвинулся с места."""
    distance_m = _as_float(trip.get("distance_m"))
    max_speed = _as_float(trip.get("max_speed_kmh"))
    return distance_m < CANCELLED_DISTANCE_M and max_speed < CANCELLED_MAX_SPEED_KMH


def _cancelled_report(trip):
    """Протокол отменённой/пробной сессии: без оценки и без штрафа EXP."""
    distance_m = _as_float(trip.get("distance_m"))
    max_speed = _as_float(trip.get("max_speed_kmh"))
    duration = _as_float(trip.get("duration_sec"))
    metrics = {
        "checklist": _as_bool(trip.get("checklist_completed")),
        "klub_configured": _as_bool(trip.get("klub_configured")),
        "dsp_cleared": _as_bool(trip.get("dsp_cleared")),
        "epk_trips": _as_int(trip.get("epk_trips")),
        "overspeed_count": _as_int(trip.get("overspeed_count")),
        "overspeed_sec": round(_as_float(trip.get("overspeed_sec")), 1),
        "overspeed_max_kmh": round(_as_float(trip.get("overspeed_max_kmh")), 1),
        "target_distance_m": round(_as_float(trip.get("target_distance_m")), 1),
        "approach_speed_kmh": round(_as_float(trip.get("approach_speed_kmh")) or 20.0, 1),
        "approach_overspeed_count": _as_int(trip.get("approach_overspeed_count")),
        "approach_overspeed_sec": round(_as_float(trip.get("approach_overspeed_sec")), 1),
        "approach_overspeed_max_kmh": round(_as_float(trip.get("approach_overspeed_max_kmh")), 1),
        "max_speed_kmh": round(max_speed, 1),
        "distance_m": round(distance_m, 1),
        "harsh_brakes": _as_int(trip.get("harsh_brakes")),
        "duration_sec": round(duration, 1),
        "complete": False,
        "cancelled": True,
    }
    return {
        "grade": 0,
        "grade_title": "Отменён (пробный запуск)",
        "score": 0.0,
        "cancelled": True,
        "metrics": metrics,
        "strengths": [],
        "warnings": [],
        "recommendations": [
            "Для зачёта рейса выполните поездку: трогание, движение и остановку "
            "по заданному месту. Технический запуск без движения оценку не меняет."
        ],
        "summary": (
            "Пробный/технический запуск: локомотив не двигался с места "
            "(пробег %.2f км, максимальная скорость %.1f км/ч). "
            "Рейс не оценивается, опыт и средний балл не изменяются."
            % (distance_m / 1000.0, max_speed)
        ),
    }


def _notes_word(n):
    """Правильное русское склонение: 1 замечание, 2-4 замечания, 5+ замечаний."""
    n = abs(int(n))
    if n % 10 == 1 and n % 100 != 11:
        return "замечание"
    if 2 <= n % 10 <= 4 and not 12 <= n % 100 <= 14:
        return "замечания"
    return "замечаний"


def _summary_text(grade, trip, moved, strengths, warnings):
    """Короткая сводка для карточки профиля (1-2 абзаца)."""
    if not moved:
        return ("Учебная поездка не выполнена: локомотив практически не двигался, "
                "метрики движения не набраны. Подготовка к рейсу отработана не "
                "полностью — повторите процедуру приёмки и выполните трогание.")
    negative = len(warnings)
    word = _notes_word(negative)
    if grade == 5:
        text = ("Рейс выполнен уверенно: порядок приёмки, настройка систем "
                "безопасности и связь с дежурным соблюдены, режим ведения поезда "
                "безопасен. Курсант готов к самостоятельной работе.")
    elif grade == 4:
        text = ("Рейс выполнен в целом безопасно; отмечено %d %s. Ведение поезда "
                "и торможение — с небольшими погрешностями." % (negative, word))
    elif grade == 3:
        text = ("Рейс выполнен с нарушениями, требующими отработки: %d %s "
                "по безопасности и организации движения. Требуется повторный "
                "инструктаж и контроль." % (negative, word))
    else:
        text = ("Рейс не может быть зачтён: зафиксированы грубые нарушения правил "
                "безопасности движения (%d %s). Требуется повторная "
                "практика под наблюдением инструктора." % (negative, word))

    if not _as_bool(trip.get("checklist_completed")) or not _as_bool(trip.get("klub_configured")):
        text += " Отдельно проверьте полноту подготовки локомотива к рейсу."
    return text


# ---------------------------------------------------------------------------
# Профиль курсанта и ранг
# ---------------------------------------------------------------------------
def _rank_for_exp(exp):
    if exp >= 3000:
        return "Машинист 1 класса"
    if exp >= 1500:
        return "Машинист 2 класса"
    if exp >= 500:
        return "Машинист 3 класса"
    return "Машинист без класса"


def _exp_delta(grade):
    grade = _as_int(grade)
    if grade == 5:
        return 250
    if grade == 4:
        return 150
    if grade == 3:
        return 50
    return -100


def _trip_exp_delta(report):
    return _exp_delta(report.get("grade"))


def update_history(report, trip, history):
    """Добавить рейс в журнал, обновить опыт и рассчитать звание по EXP."""
    if not isinstance(history, dict):
        history = {}

    trips_list = history.get("trips")
    if not isinstance(trips_list, list):
        trips_list = []

    trip_id = trip.get("trip_id") or trip.get("started_at") or report.get("saved_at")

    # Повторный разбор того же рейса: заменяем запись, а не дублируем
    replaced = False
    previous_exp_delta = 0
    prior_exp = max(0, _as_int(history.get("exp")))
    for i, item in enumerate(trips_list):
        if isinstance(item, dict) and item.get("trip_id") == trip_id:
            previous_exp_delta = _as_int(item.get("exp_delta"))
            trips_list[i] = _trip_record(report, trip, _trip_exp_delta(report))
            replaced = True
            break
    if not replaced:
        trips_list.append(_trip_record(report, trip, _trip_exp_delta(report)))

    # Сортируем от новых к старым: свежий рейс первым в журнале
    trips_list.sort(key=lambda r: str(r.get("started_at", "")), reverse=True)

    # Имя и Фамилию курсант задаёт в лаунчере (driver_name): сохраняем его
    driver_name = history.get("driver_name")

    total_trips = len(trips_list)
    total_distance_m = sum(_as_float(t.get("distance_m")) for t in trips_list)
    grades = [max(2, min(5, _as_int(t.get("grade"), 2))) for t in trips_list]
    avg_grade = round(sum(grades) / float(len(grades)), 2) if grades else 0.0
    current_exp_delta = _trip_exp_delta(report)
    # Старые профили без накопленного exp мигрируют суммой уже сохранённых дельт.
    if "exp" not in history:
        prior_exp = max(0, sum(_as_int(t.get("exp_delta", _exp_delta(t.get("grade"))))
                                for t in trips_list if isinstance(t, dict)))
    exp = max(0, prior_exp - previous_exp_delta + current_exp_delta)
    rank = _rank_for_exp(exp)

    # Следующий ранг и сколько до него: прогресс в карточке курсанта
    rank_idx = next((i for i, r in enumerate(RANKS) if r["name"] == rank), 0)
    next_rank = RANKS[rank_idx + 1] if rank_idx + 1 < len(RANKS) else None

    history.clear()
    history.update({
        "type": "magistral-profile-history",
        "version": 1,
        "updated_at": datetime.now().strftime("%Y-%m-%dT%H:%M:%S"),
        "driver_name": driver_name,
        "trips_total": total_trips,
        "distance_m": round(total_distance_m, 1),
        "distance_km": round(total_distance_m / 1000.0, 3),
        "avg_grade": avg_grade,
        "exp": exp,
        "rank": rank,
        "ranks": [r["name"] for r in RANKS],
        "next_rank": ({
            "name": next_rank["name"],
            "exp_needed": max(0, next_rank["exp"] - exp),
        } if next_rank else None),
        "last_grade": report["grade"],
        "last_grade_title": report["grade_title"],
        "last_trip": report,
        "trips": trips_list[:200],
    })
    return history


def _trip_record(report, trip, exp_delta=None):
    """Компактная запись рейса для журнала профиля."""
    metrics = report["metrics"]
    context = trip.get("context") or {}
    return {
        "trip_id": trip.get("trip_id") or trip.get("started_at") or "",
        "started_at": trip.get("started_at") or trip.get("trip_id") or "",
        "finished_at": trip.get("saved_at") or "",
        "grade": report["grade"],
        "grade_title": report["grade_title"],
        "score": report["score"],
        "exp_delta": _trip_exp_delta(report) if exp_delta is None else int(exp_delta),
        "distance_m": metrics["distance_m"],
        "distance_km": round(metrics["distance_m"] / 1000.0, 3),
        "max_speed_kmh": metrics["max_speed_kmh"],
        "duration_sec": metrics["duration_sec"],
        "epk_trips": metrics["epk_trips"],
        "overspeed_count": metrics["overspeed_count"],
        "overspeed_sec": metrics["overspeed_sec"],
        "harsh_brakes": metrics["harsh_brakes"],
        "checklist": metrics["checklist"],
        "klub_configured": metrics["klub_configured"],
        "dsp_cleared": metrics["dsp_cleared"],
        "complete": metrics["complete"],
        "station": context.get("station", ""),
        # Контекст для колонки «Сценарий и локомотив»
        "locomotive": context.get("locomotive", "ТУ10"),
        "loco_id": context.get("loco_id", ""),
        "scenario_title": context.get("scenario_title", ""),
        "scenario": context.get("scenario", ""),
    }


# ---------------------------------------------------------------------------
# Необязательное обогащение локальной LLM (Ollama / llama-cpp-python)
# ---------------------------------------------------------------------------
def _report_for_prompt(report, trip):
    return {
        "grade": report["grade"],
        "metrics": report["metrics"],
        "strengths": report["strengths"],
        "warnings": report["warnings"],
        "recommendations": report["recommendations"],
    }


def enrich_with_ollama(report, trip, timeout=4.0):
    """Короткий вывод локальной модели Ollama (если запущена). Возвращает текст."""
    base = os.environ.get("OLLAMA_HOST", "http://127.0.0.1:11434").rstrip("/")
    model = os.environ.get("MAGISTRAL_LLM_MODEL")
    # Пробуем Ollama только если установлена переменная, которая заведомо
    # может ответить: опрос /api/tags делает urlopen таймаут недостижимым на
    # Windows, поэтому сначала синхронная проверка порта с малым таймаутом.
    if os.environ.get("MAGISTRAL_LLM_DISABLE") == "1":
        return None
    host_port = base.split("//", 1)[-1].split("/", 1)[0]
    host, _, port = host_port.partition(":")
    try:
        sock = socket.create_connection((host or "127.0.0.1", int(port or 11434)),
                                        timeout=0.3)
        sock.close()
    except OSError:
        return None

    try:
        if not model:
            with urllib.request.urlopen(base + "/api/tags", timeout=1.0) as resp:
                data = json.loads(resp.read().decode("utf-8", "ignore"))
            names = [m.get("name", "") for m in data.get("models", [])]
            if not names:
                return None
            model = next((n for n in names if "qwen" in n.lower()), names[0])

        prompt = (
            "Ты — инструктор тяги и машинист-наставник тепловоза ТУ10. "
            "На основе протокола рейса дай 2-3 предложения вывода на русском "
            "без списков: что отработано, на что обратить внимание. "
            "Протокол: " + json.dumps(_report_for_prompt(report, trip), ensure_ascii=False)
        )
        # stream=false: ждём один короткий ответ, вызов идёт в фоне
        req = urllib.request.Request(
            base + "/api/generate",
            data=json.dumps({
                "model": model,
                "prompt": prompt,
                "stream": False,
                "options": {"num_predict": 120, "temperature": 0.3},
            }).encode("utf-8"),
            headers={"Content-Type": "application/json"},
        )
        with urllib.request.urlopen(req, timeout=timeout) as resp:
            body = json.loads(resp.read().decode("utf-8", "ignore"))
        text = (body.get("response") or "").strip()
        if text:
            return {"engine": "ollama", "model": model, "text": text}
    except Exception:
        return None
    return None


def enrich_with_llama_cpp(report, trip, timeout=4.0):
    """Вывод llama-cpp-python с локальной GGUF-моделью (офлайн, если установлен)."""
    model_path = os.environ.get("MAGISTRAL_LLM_GGUF")
    if not model_path or not os.path.exists(model_path):
        return None
    try:
        from llama_cpp import Llama  # необязательная зависимость
        # Небольшой контекст и короткий ответ: обогащение должно быть быстрым
        llm = Llama(model_path=model_path, n_ctx=1024, verbose=False)
        prompt = ("Ты — инструктор тепловоза ТУ10. Дай 2-3 предложения вывода "
                  "по протоколу рейса на русском:\n" +
                  json.dumps(_report_for_prompt(report, trip), ensure_ascii=False) +
                  "\nВывод:")
        out = llm(prompt, max_tokens=120, temperature=0.3)
        text = ""
        if isinstance(out, dict) and out.get("choices"):
            text = (out["choices"][0].get("text") or "").strip()
        if text:
            return {"engine": "llama-cpp-python", "model": os.path.basename(model_path),
                    "text": text}
    except Exception:
        return None
    return None


def optional_enrichment(report, trip):
    """Обогащение текущего (последнего) протокола локальной LLM, если есть."""
    for engine in (enrich_with_ollama, enrich_with_llama_cpp):
        result = engine(report, trip)
        if result:
            return result
    return None


# ---------------------------------------------------------------------------
# Основной сценарий
# ---------------------------------------------------------------------------
def process(trip_path=None, use_llm=True, quiet=False):
    """Разобрать рейс и обновить профиль. Возвращает (history, report) или None."""
    started = time.perf_counter()
    path = trip_path or LAST_TRIP_PATH

    raw = _read_json(path, None)
    trip = _flatten_trip(raw)
    if trip is None:
        log("нет данных рейса в %s" % path)
        return None

    trip_id = trip.get("trip_id") or trip.get("started_at") or ""
    saved_at = trip.get("saved_at") or ""

    # Уже разобранный рейс не дублируем, но профиль всё равно отдаём лаунчеру
    processed = _read_json(PROCESSED_PATH, {})
    if (not trip_path and isinstance(processed, dict)
            and processed.get("trip_id") == trip_id
            and processed.get("saved_at") == saved_at):
        history = _read_json(HISTORY_PATH, {})
        if isinstance(history, dict) and history.get("last_trip"):
            log("рейс уже разобран (%s), журнал не изменён" % trip_id)
            return history, history["last_trip"]

    # Технический/пробный запуск (поезд не сдвинулся): не засчитываем как
    # провальный рейс с оценкой 2 и штрафом EXP, а помечаем отменённым.
    if is_cancelled_trip(trip):
        report = _cancelled_report(trip)
        report["saved_at"] = saved_at or datetime.now().strftime("%Y-%m-%dT%H:%M:%S")
        history = _read_json(HISTORY_PATH, {})
        if not isinstance(history, dict):
            history = {}
        _write_json_atomic(LAST_REPORT_PATH, report)
        if not trip_path:
            _write_json_atomic(PROCESSED_PATH, {"trip_id": trip_id, "saved_at": saved_at})
        log("рейс %s: пробный/технический запуск без движения - отменён, "
            "профиль не изменён" % (trip_id or "—"))
        if not quiet:
            print("=== ПРОБНЫЙ ЗАПУСК (ОТМЕНЁН) ===\n" + report["summary"])
        return history, report

    report = evaluate_trip(trip)
    report["saved_at"] = saved_at or datetime.now().strftime("%Y-%m-%dT%H:%M:%S")
    report["exp_delta"] = _trip_exp_delta(report)

    # Обогащение локальной LLM (необязательно, с таймаутом)
    report["llm"] = None
    if use_llm:
        report["llm"] = optional_enrichment(report, trip)

    history = update_history(report, trip, _read_json(HISTORY_PATH, {}))
    _write_json_atomic(HISTORY_PATH, history)

    # «Последний протокол» в карточке профиля: полный разбор кладём рядом с
    # журналом. Если для рейса нет места в журнале (например, пустая поездка
    # без движения), лаунчеру всё равно есть что показать.
    if isinstance(history.get("last_trip"), dict):
        _write_json_atomic(LAST_REPORT_PATH, history["last_trip"])
    else:
        record = _trip_record(report, trip)
        record["metrics"] = report["metrics"]
        record["strengths"] = report["strengths"]
        record["warnings"] = report["warnings"]
        record["recommendations"] = report["recommendations"]
        record["summary"] = report["summary"]
        record["llm"] = report["llm"]
        _write_json_atomic(LAST_REPORT_PATH, record)

    if not trip_path:
        _write_json_atomic(PROCESSED_PATH, {"trip_id": trip_id, "saved_at": saved_at})

    elapsed_ms = (time.perf_counter() - started) * 1000.0
    log("рейс %s: оценка %d (%s), балл %.1f, рейсов %d, средний %.2f, ранг «%s», %.0f мс"
        % (trip_id or "—", report["grade"], report["grade_title"], report["score"],
           history["trips_total"], history["avg_grade"], history["rank"], elapsed_ms))

    if not quiet:
        print(_console_report(report, history))
    return history, report


def _console_report(report, history):
    m = report["metrics"]
    lines = [
        "",
        "=== ПРОТОКОЛ ИИ-ИНСТРУКТОРА MAGISTRAL ===",
        "Оценка: %d — %s (балл %.1f/100)" % (report["grade"], report["grade_title"],
                                             report["score"]),
        "Чек-лист: %s | КЛУБ-У: %s | ДСП: %s" % (
            "да" if m["checklist"] else "нет",
            "да" if m["klub_configured"] else "нет",
            "да" if m["dsp_cleared"] else "нет"),
        "ЭПК: %d | Превышения: %d (%.1f с) | Резких торможений: %d" % (
            m["epk_trips"], m["overspeed_count"], m["overspeed_sec"], m["harsh_brakes"]),
        "Пробег: %.2f км | Макс. скорость: %.1f км/ч | %.0f с" % (
            m["distance_m"] / 1000.0, m["max_speed_kmh"], m["duration_sec"]),
        "",
        report["summary"],
    ]
    for title, items in (("Сильные стороны", report["strengths"]),
                         ("Замечания по безопасности", report["warnings"]),
                         ("Рекомендации", report["recommendations"])):
        if items:
            lines.append("")
            lines.append(title + ":")
            lines.extend("  - " + item for item in items)
    lines.extend([
        "",
        "Ранг: %s | Рейсов: %d | Накат: %.2f км | Средний балл: %.2f" % (
            history.get("rank", "—"), int(history.get("trips_total", 0) or 0),
            float(history.get("distance_km", 0.0) or 0.0),
            float(history.get("avg_grade", 0.0) or 0.0)),
    ])
    return "\n".join(lines)


def main(argv=None):
    parser = argparse.ArgumentParser(description="Локальный ИИ-инструктор MAGISTRAL")
    parser.add_argument("--trip", help="JSON рейса (по умолчанию deploy/ai/last_trip.json)")
    parser.add_argument("--quiet", action="store_true", help="без вывода в консоль")
    parser.add_argument("--no-llm", action="store_true",
                        help="только экспертный движок, без Ollama/llama-cpp")
    args = parser.parse_args(argv)

    try:
        result = process(trip_path=args.trip, use_llm=not args.no_llm, quiet=args.quiet)
    except Exception as exc:  # любой сбой не должен ронять лаунчер
        log("ошибка разбора: %r" % (exc,))
        return 2

    return 0 if result else 1


if __name__ == "__main__":
    sys.exit(main())
