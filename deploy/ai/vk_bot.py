# -*- coding: utf-8 -*-
"""Локальный VK Bots Long Poll сервис MAGISTRAL.

Сервис не требует входящих соединений: он сам опрашивает VK API. Токен
читается из vk_token.txt при каждом цикле, поэтому пустой файл не является
ошибкой и токен можно положить уже после запуска лаунчера.
"""
import json
import os
import re
import time
import ctypes
import urllib.parse
import urllib.request
from datetime import datetime

AI_DIR = os.path.dirname(os.path.abspath(__file__))


def _token_path():
    """Токен не хранится в deploy: VK_TOKEN_FILE либо
    %APPDATA%\\MAGISTRAL\\vk_token.txt (путь в deploy - только запасной)."""
    override = os.environ.get("VK_TOKEN_FILE", "").strip()
    if override:
        return override
    appdata = os.environ.get("APPDATA", "").strip()
    if appdata:
        return os.path.join(appdata, "MAGISTRAL", "vk_token.txt")
    return os.path.join(AI_DIR, "vk_token.txt")


TOKEN_PATH = _token_path()
STATE_PATH = os.path.join(AI_DIR, "vk_link_state.json")
HISTORY_PATH = os.path.join(AI_DIR, "profile_history.json")
PID_PATH = os.path.join(AI_DIR, "vk_bot.pid")
LOG_PATH = os.path.join(AI_DIR, "vk_bot.log")
API = "https://api.vk.com/method/"
VERSION = "5.199"
GROUP_ID = 241414363
CODE_RE = re.compile(r"^MAG-[A-Z0-9]{4,8}$", re.I)
CODE_TTL_SEC = 600
BIND_MAX_FAILS = 5
BIND_FAIL_WINDOW_SEC = 600
_bind_failures = {}


def _pid_alive(pid):
    """Жив ли процесс (на Windows os.kill(pid, 0) завершает процесс!)."""
    try:
        pid = int(pid)
    except (TypeError, ValueError):
        return False
    if pid <= 0:
        return False
    if os.name == "nt":
        try:
            kernel32 = ctypes.windll.kernel32
            handle = kernel32.OpenProcess(0x1000, False, pid)
            if not handle:
                return False
            try:
                code = ctypes.c_ulong(0)
                return bool(kernel32.GetExitCodeProcess(handle, ctypes.byref(code))) and code.value == 259
            finally:
                kernel32.CloseHandle(handle)
        except Exception:  # noqa: BLE001
            return False
    try:
        os.kill(pid, 0)
    except OSError:
        return False
    return True
UNAUTHORIZED_TEXT = ("Аккаунт не привязан. Откройте лаунчер MAGISTRAL, нажмите "
                     "«Войти через ВКонтакте» и отправьте сюда код MAG-XXXX")
MUTEX_NAME = "Global\\MagistralVkBotMutex"
_mutex_handle = None


def log(message, error=None):
    """Подробный журнал без записи токена и чувствительных параметров."""
    try:
        suffix = ""
        if error is not None:
            suffix = " [%s: %s]" % (type(error).__name__, str(error))
        for rotate_path in (LOG_PATH, os.path.join(AI_DIR, "vk_bot_launcher.log")):
            try:
                if os.path.getsize(rotate_path) > 2 * 1024 * 1024:
                    os.replace(rotate_path, rotate_path + ".1")
            except OSError:
                pass
        with open(LOG_PATH, "a", encoding="utf-8") as f:
            f.write("%s vk_bot: %s%s\n" %
                    (datetime.now().strftime("%Y-%m-%d %H:%M:%S"), message, suffix))
    except OSError:
        pass


def read_json(path, default):
    try:
        with open(path, "r", encoding="utf-8") as f:
            value = json.load(f)
        return value if isinstance(value, dict) else default
    except (OSError, ValueError):
        return default


def write_json(path, data):
    tmp = path + ".tmp"
    try:
        with open(tmp, "w", encoding="utf-8") as f:
            json.dump(data, f, ensure_ascii=False, indent=2)
            f.flush()
            os.fsync(f.fileno())
        os.replace(tmp, path)
        return True
    except OSError:
        return False


def token():
    try:
        with open(TOKEN_PATH, "r", encoding="utf-8-sig") as f:
            value = f.read().strip()
            if not value:
                log("vk_token.txt пуст")
            return value
    except OSError:
        log("vk_token.txt не найден")
        return ""


def api(method, access_token, **params):
    params.update(access_token=access_token, v=VERSION)
    body = urllib.parse.urlencode(params).encode("utf-8")
    try:
        with urllib.request.urlopen(API + method, data=body, timeout=35) as response:
            result = json.loads(response.read().decode("utf-8"))
    except Exception as exc:
        log("HTTP/API запрос %s завершился ошибкой" % method, exc)
        raise
    if "error" in result:
        error = result["error"]
        log("VK API %s отклонил запрос: error_code=%s subcode=%s msg=%s" %
            (method, error.get("error_code"), error.get("error_subcode"),
             error.get("error_msg")))
        if method == "groups.getLongPollServer" and error.get("error_code") == 15:
            log("Требуется токен сообщества с правом сообщений и включённым "
                "сообщениями сообщества: VK API не разрешил Long Poll")
        raise RuntimeError(str(error))
    log("VK API %s: OK" % method)
    return result.get("response", {})


def history():
    return read_json(HISTORY_PATH, {"exp": 0, "rank": "Машинист без класса", "trips": []})


def display_name(data):
    return (str(data.get("first_name", "")).strip() + " " +
            str(data.get("last_name", "")).strip()).strip() or "Машинист"


def linked_user_id(state):
    """Возвращает VK ID только для явно активной привязки."""
    if not state.get("linked", False):
        return None
    value = state.get("vk_id", state.get("linked_vk_id"))
    try:
        return int(value) if value is not None else None
    except (TypeError, ValueError):
        return None


def is_authorized(state, user_id):
    try:
        return linked_user_id(state) == int(user_id)
    except (TypeError, ValueError):
        return False


def card_text(data):
    trips = data.get("trips")
    count = len(trips) if isinstance(trips, list) else int(data.get("trips_total", 0) or 0)
    exp = int(data.get("exp", 0) or 0)
    thresholds = ((500, "Машинист 3 класса"), (1500, "Машинист 2 класса"),
                  (3000, "Машинист 1 класса"))
    next_rank = next(((need, name) for need, name in thresholds if exp < need), None)
    progress = ("До %s: %s EXP" % (next_rank[1], next_rank[0] - exp)
                if next_rank else "Достигнуто максимальное звание")
    avg = data.get("avg_grade", 0)
    return ("🚆 МАГИСТРАЛ — карточка машиниста\n\n"
            "👤 ФИО: %s\n🏅 Звание: %s\n⚡ Опыт: %s EXP\n📈 %s\n"
            "🛤 Всего рейсов: %s\n⭐ Средний балл: %s" %
            (data.get("driver_name") or "Иван Петров",
             data.get("rank") or "Машинист без класса",
             exp, progress, count, avg if avg else "—"))


def keyboard():
    value = {"one_time": False, "buttons": [
        [{"action": {"type": "text", "label": "Мой профиль"}, "color": "primary"},
         {"action": {"type": "text", "label": "Мои поездки"}, "color": "secondary"}],
        [{"action": {"type": "text", "label": "Помощь"}, "color": "secondary"},
         {"action": {"type": "text", "label": "Отвязать аккаунт"}, "color": "negative"}]
    ]}
    # VK API принимает keyboard именно как JSON-строку, а не как Python-словарь.
    return json.dumps(value, ensure_ascii=False, separators=(",", ":"))


def send(access_token, user_id, text):
    keyboard_json = keyboard()
    params = {
        "user_id": int(user_id),
        "random_id": int(time.time() * 1000) % 2147483647,
        "message": text,
        "keyboard": keyboard_json,
    }
    try:
        api("messages.send", access_token, **params)
    except RuntimeError as exc:
        # VK error 912 означает, что в настройках сообщества выключена
        # функция чат-бота. В этом случае клавиатура отклоняется целиком,
        # поэтому повторяем тот же ответ без неё, чтобы бот не замолкал.
        if "error_code': 912" not in str(exc) and '"error_code": 912' not in str(exc):
            raise
        log("VK отклонил keyboard (error 912), повторяем messages.send без клавиатуры")
        params.pop("keyboard", None)
        params["random_id"] = int(time.time() * 1000) % 2147483647
        api("messages.send", access_token, **params)


def trip_timestamp(trip):
    return str(trip.get("finished_at") or trip.get("saved_at") or
               trip.get("trip_id") or trip.get("started_at") or "")


def latest_trip_timestamp(data):
    trips = data.get("trips") if isinstance(data.get("trips"), list) else []
    return max((trip_timestamp(t) for t in trips), default="")


def trip_id(trip):
    return str(trip.get("trip_id") or trip.get("finished_at") or
               trip.get("saved_at") or trip.get("started_at") or "")


def trips_text(data):
    trips = data.get("trips") if isinstance(data.get("trips"), list) else []
    if not trips:
        return "🛤 У вас пока нет завершённых рейсов."
    lines = ["🛤 Последние рейсы:"]
    for trip in trips[:5]:
        date = str(trip.get("finished_at") or trip.get("saved_at") or
                   trip.get("trip_id") or trip.get("started_at") or "—").replace("T", " ")[:16]
        route = trip.get("station") or trip.get("scenario_title") or trip.get("scenario") or "Маршрут не указан"
        grade = trip.get("grade", "—")
        delta = int(trip.get("exp_delta", 0) or 0)
        verdict = trip.get("grade_title") or trip.get("summary") or "Рейс завершён"
        lines.append("\n📅 %s\n🚉 %s\n⭐ Оценка: %s · EXP: %+d\n💬 %s" %
                     (date, route, grade, delta, str(verdict)[:140]))
    return "".join(lines)


def bind(access_token, user_id, code):
    state = read_json(STATE_PATH, {})
    expected = str(state.get("code", "")).upper()
    # Rate-limit: не более 5 неверных попыток за 10 минут с одного vk_id.
    now = time.time()
    uid = int(user_id)
    fails = [t for t in _bind_failures.get(uid, []) if now - t < BIND_FAIL_WINDOW_SEC]
    _bind_failures[uid] = fails
    if len(fails) >= BIND_MAX_FAILS:
        log("Слишком много неверных попыток кода от vk_id=%s — временно заблокировано" % user_id)
        return False
    expires = state.get("expires_at")
    if expires is not None:
        try:
            if time.time() > float(expires):
                log("Код привязки истёк")
                return False
        except (TypeError, ValueError):
            pass
    if not expected or code.upper() != expected:
        fails.append(now)
        _bind_failures[uid] = fails
        log("Код отклонён: неверный или устаревший код")
        return False
    if state.get("linked_vk_id") and int(state["linked_vk_id"]) != int(user_id):
        send(access_token, user_id, "Этот код привязки уже использован.")
        return True
    users = api("users.get", access_token, user_ids=int(user_id), fields="")
    if not users:
        send(access_token, user_id, "Не удалось получить данные профиля VK. Повторите попытку.")
        return True
    vk_name = display_name(users[0])
    log("Код принят, пользователь VK id=%s, имя=%s" % (user_id, vk_name))
    data = history()
    trips = data.get("trips") if isinstance(data.get("trips"), list) else []
    latest_trip = max(trips, key=trip_timestamp, default=None)
    state["last_trip_timestamp"] = trip_timestamp(latest_trip) if latest_trip else ""
    state["last_trip_id"] = trip_id(latest_trip) if latest_trip else ""
    state["last_notified_trip_id"] = state["last_trip_id"]
    state.update({"code": "", "linked": True, "vk_id": int(user_id),
                  "linked_vk_id": int(user_id), "vk_name": vk_name,
                  "linked_at": time.strftime("%Y-%m-%dT%H:%M:%S")})
    data["driver_name"] = vk_name
    write_json(HISTORY_PATH, data)
    write_json(STATE_PATH, state)
    _bind_failures.pop(uid, None)
    send(access_token, user_id,
         "Профиль привязан! Добро пожаловать в систему МАГИСТРАЛЬ, %s. Текущий опыт: %s EXP" %
         (vk_name, int(data.get("exp", 0) or 0)))
    return True


def handle_message(access_token, message):
    if message.get("out") == 1:
        log("Исходящее сообщение пропущено")
        return
    user_id = message.get("from_id") or message.get("peer_id")
    text = str(message.get("text", "")).strip()
    normalized = re.sub(r"\s+", "", text).upper()
    log("Получено сообщение: from_id=%s length=%d" % (user_id, len(text)))
    if not user_id or not text:
        return
    if CODE_RE.match(normalized):
        if bind(access_token, user_id, normalized):
            return
        send(access_token, user_id, "Код привязки не найден или уже использован.")
        return
    command = text.casefold()
    if command in ("профиль", "мой профиль", "начать", "начать работу", "/start"):
        state = read_json(STATE_PATH, {})
        if is_authorized(state, user_id):
            send(access_token, user_id, card_text(history()))
        else:
            send(access_token, user_id, UNAUTHORIZED_TEXT)
    elif command in ("мои поездки", "поездки"):
        state = read_json(STATE_PATH, {})
        send(access_token, user_id, trips_text(history()) if is_authorized(state, user_id)
             else UNAUTHORIZED_TEXT)
    elif command == "помощь":
        send(access_token, user_id, "ℹ️ Выберите кнопку ниже: профиль, поездки или отвязка аккаунта.")
    elif command in ("отвязать аккаунт", "отвязать"):
        state = read_json(STATE_PATH, {})
        if is_authorized(state, user_id):
            state.update({"linked": False, "code": ""})
            state.pop("linked_vk_id", None)
            state.pop("vk_id", None)
            state.pop("vk_name", None)
            state.pop("pending_code", None)
            write_json(STATE_PATH, state)
            send(access_token, user_id, "✅ Аккаунт отвязан. Для новой привязки используйте лаунчер MAGISTRAL.")
        else:
            send(access_token, user_id, UNAUTHORIZED_TEXT)


def poll(access_token, server):
    query = urllib.parse.urlencode({"act": "a_check", "key": server["key"],
                                    "wait": 15, "ts": server["ts"]})
    # groups.getLongPollServer уже возвращает полный HTTPS URL (не добавляем
    # схему повторно); параметры проверки добавляем к возможному query URL.
    poll_url = str(server["server"]).strip()
    if not poll_url.startswith(("https://", "http://")):
        poll_url = "https://" + poll_url.lstrip("/")
    parts = urllib.parse.urlsplit(poll_url)
    existing_query = urllib.parse.parse_qsl(parts.query, keep_blank_values=True)
    existing_query.extend(urllib.parse.parse_qsl(query, keep_blank_values=True))
    poll_url = urllib.parse.urlunsplit((parts.scheme, parts.netloc, parts.path,
                                        urllib.parse.urlencode(existing_query), ""))
    try:
        with urllib.request.urlopen(poll_url, timeout=20) as response:
            raw = response.read().decode("utf-8", errors="replace")
            result = json.loads(raw)
    except Exception as exc:
        log("Long Poll a_check ошибка (url host=%s)" % parts.netloc, exc)
        raise
    if "ts" in result:
        server["ts"] = result["ts"]
    if result.get("failed"):
        log("Long Poll вернул failed=%s" % result.get("failed"))
        return None
    updates = result.get("updates", [])
    if updates:
        log("Long Poll получил событий: %s" % len(updates))
    return updates


def drop_stale_updates(updates, started_at):
    """При старте не обрабатывает накопленные события старше 30 секунд."""
    fresh = []
    for update in updates:
        obj = update.get("object", update)
        message = obj.get("message", obj) if isinstance(obj, dict) else {}
        event_time = message.get("date") if isinstance(message, dict) else None
        try:
            if event_time is not None and float(event_time) < started_at - 30:
                log("Старое событие пропущено: age=%ss" %
                    int(started_at - float(event_time)))
                continue
        except (TypeError, ValueError):
            pass
        fresh.append(update)
    return fresh


def _clip_text(value, max_len):
    """Сжать пробелы и ограничить длину строки для сообщения ВК."""
    text = " ".join(str(value or "").split())
    if len(text) <= max_len:
        return text
    return text[:max_len - 1].rstrip() + "…"


def _brief_items(items, limit=2, max_len=280):
    """Вернуть до limit коротких пунктов списка для сообщения ВК."""
    if not isinstance(items, list):
        return []
    result = []
    for item in items:
        text = _clip_text(item, max_len)
        if not text:
            continue
        result.append(text)
        if len(result) >= limit:
            break
    return result


def _trip_report(data, trip):
    """Полный отчёт last_trip, если он относится именно к этому рейсу."""
    report = data.get("last_trip")
    if not isinstance(report, dict):
        return {}
    report_time = str(report.get("saved_at") or "")
    trip_time = trip_timestamp(trip)
    if report_time and trip_time and report_time == trip_time:
        return report
    return {}


def notify_trip(access_token, state, data):
    user_id = state.get("linked_vk_id")
    trips = data.get("trips") if isinstance(data.get("trips"), list) else []
    if not user_id or not trips:
        return
    baseline = str(state.get("last_trip_timestamp", ""))
    new_trips = [item for item in trips if trip_timestamp(item) > baseline]
    if not new_trips:
        return
    trip = min(new_trips, key=trip_timestamp)
    current_trip_id = trip_id(trip)
    if not current_trip_id or current_trip_id == state.get("last_notified_trip_id"):
        return
    text = ("Рейс завершён. Оценка: %s (%s). Изменение опыта: %+d EXP.\nТекущий опыт: %d EXP" %
            (trip.get("grade", "—"), trip.get("grade_title", "—"),
             int(trip.get("exp_delta", 0) or 0), int(data.get("exp", 0) or 0)))
    report = _trip_report(data, trip)
    if report:
        summary = _clip_text(report.get("summary"), 600)
        if summary:
            text += "\n\nРезюме инструктора: " + summary
        strengths = _brief_items(report.get("strengths"), limit=2)
        if strengths:
            text += "\n\nСильные стороны:\n" + "\n".join("— " + item for item in strengths)
        warnings = _brief_items(report.get("warnings"), limit=2)
        if warnings:
            text += "\n\nЗамечания:\n" + "\n".join("— " + item for item in warnings)
    try:
        send(access_token, user_id, text)
        state["last_notified_trip_id"] = current_trip_id
        state["last_trip_id"] = current_trip_id
        state["last_trip_timestamp"] = trip_timestamp(trip)
        write_json(STATE_PATH, state)
    except Exception:
        pass


def acquire_mutex():
    """Атомарная блокировка процесса через именованный Windows-мьютекс."""
    global _mutex_handle
    if os.name != "nt":
        return True
    kernel32 = ctypes.windll.kernel32
    kernel32.CreateMutexW.restype = ctypes.c_void_p
    _mutex_handle = kernel32.CreateMutexW(None, False, MUTEX_NAME)
    if not _mutex_handle:
        log("Не удалось создать глобальный mutex")
        return False
    if kernel32.GetLastError() == 183:  # ERROR_ALREADY_EXISTS
        log("Второй экземпляр отклонён mutex: %s" % MUTEX_NAME)
        kernel32.CloseHandle(_mutex_handle)
        _mutex_handle = None
        return False
    return True


def release_mutex():
    global _mutex_handle
    if _mutex_handle and os.name == "nt":
        ctypes.windll.kernel32.CloseHandle(_mutex_handle)
    _mutex_handle = None


def acquire_instance():
    if not acquire_mutex():
        return False
    try:
        with open(PID_PATH, "x", encoding="ascii") as f:
            f.write(str(os.getpid()))
        return True
    except FileExistsError:
        try:
            with open(PID_PATH, "r", encoding="ascii") as f:
                old_pid = int(f.read().strip())
            if _pid_alive(old_pid):
                return False
        except (OSError, ValueError):
            try:
                os.remove(PID_PATH)
            except OSError:
                release_mutex()
                return False
            try:
                with open(PID_PATH, "x", encoding="ascii") as f:
                    f.write(str(os.getpid()))
                return True
            except OSError:
                release_mutex()
                return False


def release_instance():
    try:
        with open(PID_PATH, "r", encoding="ascii") as f:
            if int(f.read().strip()) != os.getpid():
                return
        os.remove(PID_PATH)
    except (OSError, ValueError):
        pass
    release_mutex()


def run():
    log("Сервис запущен; Python=%s; группа=%s" % (os.sys.executable, GROUP_ID))
    server = None
    startup_started_at = time.time()
    startup_filter_active = True
    try:
        last_mtime = os.path.getmtime(HISTORY_PATH)
    except OSError:
        last_mtime = 0.0
    while True:
        access_token = token()
        if not access_token:
            time.sleep(2)
            continue
        try:
            if server is None:
                log("Запрос groups.getLongPollServer")
                server = api("groups.getLongPollServer", access_token, group_id=GROUP_ID)
                log("Long Poll сервер получен")
            updates = poll(access_token, server)
            if updates is None:
                server = None
                continue
            if startup_filter_active:
                updates = drop_stale_updates(updates, startup_started_at)
                startup_filter_active = False
            for update in updates:
                obj = update.get("object", update)
                if update.get("type") == "message_new":
                    if isinstance(obj, dict) and isinstance(obj.get("message"), dict):
                        obj = obj["message"]
                    log("Обрабатывается событие %s" % update.get("type"))
                    handle_message(access_token, obj)
            try:
                mtime = os.path.getmtime(HISTORY_PATH)
            except OSError:
                mtime = 0.0
            if mtime > last_mtime:
                last_mtime = mtime
                state = read_json(STATE_PATH, {})
                notify_trip(access_token, state, history())
        except Exception as exc:
            log("Цикл сервиса остановлен ошибкой; повтор через 3 секунды", exc)
            server = None
            time.sleep(3)


if __name__ == "__main__":
    if acquire_instance():
        try:
            run()
        finally:
            log("Сервис остановлен")
            release_instance()
