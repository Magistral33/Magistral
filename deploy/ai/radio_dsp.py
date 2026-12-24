# -*- coding: utf-8 -*-
"""
Локальный голосовой дежурный по станции (ДСП) для сценария ТУ10 «магистраль».

Сервис полностью офлайновый: ни одного обращения в интернет в работу.
Обмен с симулятором - двумя JSON-файлами в этом же каталоге (deploy\\ai):

    radio_request.json <- пишет viewer, читает только этот сервис
    radio_response.json -> пишет только этот сервис, читает viewer

Сценарий работы:
    1. Модуль ТУ10 ставит в radio_state.json  ptt.pressed = true, пока
       удерживается клавиша Q (инструктор) или E (ДСП) — тангента.
    2. Сервис видит в releases.ptt_release_seq новый номер (Q/E отпущена),
       забирает накопленную запись с микрофона и распознаёт русскую речь
       локально моделью faster-whisper (модель base, скачивается один раз
       при первом запуске и дальше лежит в каталоге моделей).
    3. По регламенту переговоров и по состоянию тепловоза (дизель, тормоза,
       КЛУБ-У, чек-лист) формируется ответ дежурного и флаг dsp_cleared.
    4. Ответ озвучивается локальным голосом Windows (SAPI5 через
       win32com или pyttsx3) с наложением лёгкого эффекта рации.

Запуск (обычно поднимает лаунчер скрытно, но можно и вручную):
    python radio_dsp.py             обычный режим
    python radio_dsp.py --console   отладочный вывод в консоль
    python radio_dsp.py --setup     только установить зависимости и модель
    python radio_dsp.py --text "..." прогнать фразу через регламент без микрофона
    python radio_dsp.py --selftest  проверить регламент на наборе фраз
"""

import json
import os
import re
import shutil
import subprocess
import sys
import threading
import queue
import time
import wave
import traceback
import socket
import urllib.request
import urllib.error
from pathlib import Path

# ---------------------------------------------------------------------------
# Каталоги и файлы обмена
# ---------------------------------------------------------------------------

SCRIPT_DIR = Path(__file__).resolve().parent


def _resolve_ai_dir():
    """Каталог обмена deploy\\ai: radio_dsp.py ищется от текущего каталога
    (надзиратель запускает Python в deploy\\ai) и от каталога скрипта."""
    for start in (Path.cwd(), SCRIPT_DIR):
        d = start
        for _ in range(6):
            if (d / "radio_dsp.py").is_file():
                return d
            if d.parent == d:
                break
            d = d.parent
    return SCRIPT_DIR


def _hidden_subprocess_kwargs():
    """Скрывает консольное окно дочернего процесса Windows."""
    if os.name != "nt":
        return {}
    startupinfo = subprocess.STARTUPINFO()
    startupinfo.dwFlags |= subprocess.STARTF_USESHOWWINDOW
    startupinfo.wShowWindow = 0  # SW_HIDE
    return {"creationflags": getattr(subprocess, "CREATE_NO_WINDOW", 0),
            "startupinfo": startupinfo}


def _find_system_python():
    """Рабочий интерпретатор Python для режима «без зависимостей»: надзиратель
    мог запустить заглушку WindowsApps\\python.exe (она без sounddevice и
    faster-whisper). Кандидаты из radio_python.txt и мест установки
    проверяются импортом пакетов; py -3 видит штатный Python пользователя."""
    candidates = []

    cache = SCRIPT_DIR / "radio_python.txt"
    try:
        if cache.is_file():
            candidates.append(cache.read_text(encoding="utf-8").strip())
    except OSError:
        pass

    py = shutil.which("py")
    if py:
        candidates.append(py)

    local = os.environ.get("LOCALAPPDATA", "")
    profile = os.environ.get("USERPROFILE", "")
    for root in (local, profile + "\\AppData\\Local",
                 os.environ.get("ProgramFiles", ""),
                 os.environ.get("ProgramFiles(x86)", "")):
        if not root:
            continue
        candidates.append(os.path.join(root, "Python", "pythoncore-3.14-64", "python.exe"))
        candidates.append(os.path.join(root, "Python", "pythoncore-3.13-64", "python.exe"))
        candidates.append(os.path.join(root, "Programs", "Python", "Python314", "python.exe"))
        candidates.append(os.path.join(root, "Programs", "Python", "Python313", "python.exe"))
        candidates.append(os.path.join(root, "Programs", "Python", "Python312", "python.exe"))

    for candidate in candidates:
        if not candidate:
            continue
        if not (candidate.endswith("py.exe") or Path(candidate).is_file()):
            continue
        command = [candidate, "-3"] if candidate.lower().endswith("py.exe") else [candidate]
        try:
            probe = subprocess.run(
                command + ["-c", "import sounddevice, numpy, faster_whisper, torch, omegaconf"],
                stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=90,
                **_hidden_subprocess_kwargs())
        except (OSError, subprocess.SubprocessError):
            continue
        if probe.returncode == 0:
            return command
    return None


def _reexec_with_dependencies():
    """Если текущий интерпретатор без нужных пакетов, а рабочий найден рядом -
    перезапускаем сервис на нём (один раз, аргумент --restarted).
    Возвращает True, если перезапуск состоялся (дальше текущий процесс выходит)."""
    if missing_modules() == []:
        return False
    command = _find_system_python()
    if not command:
        return False
    # Фоновый перезапуск - через pythonw.exe (без консольного окна).
    command = list(command)
    if os.name == "nt" and command and command[0].lower().endswith("python.exe"):
        pythonw = command[0][:-10] + "pythonw.exe"
        if os.path.exists(pythonw):
            command[0] = pythonw
    log("Интерпретатор %s без пакетов распознавания - перезапуск на %s"
        % (sys.executable, " ".join(command)))
    try:
        subprocess.Popen(command + [str(Path(__file__).resolve())] + sys.argv[1:],
                         cwd=str(SCRIPT_DIR),
                         close_fds=True,
                         **_hidden_subprocess_kwargs())
        return True
    except OSError as exc:
        log("Перезапуск не удался: %s" % exc)
        return False


SCRIPT_DIR = _resolve_ai_dir()
STATE_FILE = SCRIPT_DIR / "radio_state.json"  # телеметрия, не IPC рации
REQUEST_FILE = SCRIPT_DIR / "radio_request.json"
RESPONSE_FILE = SCRIPT_DIR / "radio_response.json"
TRIP_SESSION_FILE = SCRIPT_DIR / "trip_session.json"
LOG_FILE = SCRIPT_DIR / "radio.log"
DIAGNOSTIC_LOG_FILE = SCRIPT_DIR / "radio_dsp.log"
PID_FILE = SCRIPT_DIR / "radio_dsp.pid"
KILL_FILE = SCRIPT_DIR / "radio_service_kill"
MODEL_DIR = SCRIPT_DIR / "models"
REQUIREMENTS_FILE = SCRIPT_DIR / "requirements.txt"

# Каталог моделей можно вынести за пределы deploy (большие файлы):
# переменная окружения RADIO_DSP_MODEL_DIR.
MODEL_DIR = Path(os.environ.get("RADIO_DSP_MODEL_DIR", str(MODEL_DIR)))
MODEL_DIR.mkdir(parents=True, exist_ok=True)

# Размер модели faster-whisper: base - быстрый и достаточно точный для
# коротких докладов по рации. Можно сменить на "small" или "medium".
WHISPER_MODEL = os.environ.get("RADIO_DSP_MODEL", "base")

# Частота записи с микрофона
SAMPLE_RATE = 16000          # частота распознавания (faster-whisper)
SAMPLES_PER_SEC = SAMPLE_RATE

_console = False
_log_lock = threading.Lock()


def log(msg):
    """Запись в radio.log (рядом с сервисом) и, в отладочном режиме, в консоль.
    Один файл без дублирования; при размере > 2 МБ ротация в radio.log.1."""
    line = "[%s] %s" % (time.strftime("%H:%M:%S"), msg)
    try:
        with _log_lock:
            try:
                if LOG_FILE.exists() and LOG_FILE.stat().st_size > 2 * 1024 * 1024:
                    os.replace(str(LOG_FILE), str(LOG_FILE) + ".1")
            except OSError:
                pass
            with open(LOG_FILE, "a", encoding="utf-8") as f:
                f.write(line + "\n")
    except OSError:
        pass
    if _console:
        try:
            print(line, flush=True)
        except Exception:
            pass


def initialize_diagnostic_log():
    log("=== radio_dsp boot === cwd=%s script_dir=%s state=%s ===" %
        (Path.cwd(), SCRIPT_DIR, STATE_FILE))


# ---------------------------------------------------------------------------
# Атомарная работа с JSON (симулятор читает файлы в любой момент)
# ---------------------------------------------------------------------------

def read_json(path):
    # Несколько попыток: C++-модуль периодически перезаписывает файл, и
    # одиночное чтение может застать его недописанным.
    for attempt in range(3):
        try:
            with open(path, "r", encoding="utf-8") as f:
                return json.load(f)
        except ValueError:
            if attempt < 2:
                time.sleep(0.01)
                continue
            return None
        except OSError:
            return None
    return None


def write_json_atomic(path, data):
    tmp = path.with_suffix(path.suffix + ".tmp")
    try:
        tmp.write_text(json.dumps(data, ensure_ascii=False), encoding="utf-8")
        os.replace(tmp, path)
        return True
    except OSError as exc:
        log("Не удалось записать IPC %s: %s" % (path, exc))
        return False


def write_json(path, data):
    tmp = path.with_suffix(path.suffix + ".tmp")
    try:
        with open(tmp, "w", encoding="utf-8") as f:
            json.dump(data, f, ensure_ascii=False, indent=1)
    except OSError as exc:
        log("Не удалось записать %s: %s" % (tmp.name, exc))
        return

    # Только атомарная замена. Никогда не пишем непосредственно в целевой файл.
    for _attempt in range(8):
        try:
            os.replace(tmp, path)
            return
        except OSError:
            time.sleep(0.02)

    log("Не удалось атомарно заменить %s" % path.name)
    try:
        tmp.unlink()
    except OSError:
        pass


def cleanup_files():
    """Корректное завершение: убираем pid-файл и статус рации."""
    try:
        write_json(RESPONSE_FILE, {
            "service_ready": False,
            "status_text": "ЭФИР: ПРИЁМ",
            "display_text": "",
            "dsp_cleared": False,
            "reply_id": 0,
            "recognized": "",
            "error": False,
            "error_text": "",
            "level": 0.0,
        })
    finally:
        try:
            PID_FILE.unlink()
        except OSError:
            pass


# ---------------------------------------------------------------------------
# Защита от запуска дубликатов: живой pid из radio_dsp.pid
# ---------------------------------------------------------------------------

def _pid_alive(pid):
    """Жив ли процесс с указанным pid (без побочных эффектов).

    На Windows os.kill(pid, 0) завершает процесс, поэтому используется
    OpenProcess + GetExitCodeProcess == STILL_ACTIVE (259)."""
    try:
        pid = int(pid)
    except (TypeError, ValueError):
        return False
    if pid <= 0:
        return False
    if os.name == "nt":
        try:
            import ctypes  # noqa: WPS433

            kernel32 = ctypes.windll.kernel32
            PROCESS_QUERY_LIMITED_INFORMATION = 0x1000
            handle = kernel32.OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, False, pid)
            if not handle:
                return False
            try:
                code = ctypes.c_ulong(0)
                if not kernel32.GetExitCodeProcess(handle, ctypes.byref(code)):
                    return False
                return code.value == 259  # STILL_ACTIVE
            finally:
                kernel32.CloseHandle(handle)
        except Exception:  # noqa: BLE001
            return False
    try:
        os.kill(pid, 0)
    except OSError:
        return False
    return True


def another_instance_pid():
    """pid уже работающего экземпляра сервиса или 0."""
    try:
        text = PID_FILE.read_text(encoding="utf-8").strip()
        pid = int(text) if text else 0
    except (OSError, ValueError):
        return 0
    if pid and pid != os.getpid() and _pid_alive(pid):
        return pid
    return 0


# ---------------------------------------------------------------------------
# Зависимости: при первом запуске ставим недостающие пакеты локально
# ---------------------------------------------------------------------------

REQUIRED_MODULES = {
    "faster_whisper": "faster-whisper>=1.0.3",
    "sounddevice": "sounddevice>=0.4.6",
    "numpy": "numpy",
    # Локальная нейросеть синтеза речи ДСП (работает без системного SAPI5)
    "torch": "torch",
    "omegaconf": "omegaconf",
}


def missing_modules():
    missing = []
    for module, requirement in REQUIRED_MODULES.items():
        try:
            __import__(module)
        except Exception:
            missing.append(requirement)
    return missing


def resolve_python():
    """Интерпретатор Python для автоматической установки пакетов: тот, что
    запустил сервис, иначе py -3, иначе python из PATH."""
    if sys.executable and Path(sys.executable).is_file():
        return [sys.executable]
    py = shutil.which("py")
    if py:
        return [py, "-3"]
    return ["python"]


def ensure_dependencies(auto_install=True):
    missing = missing_modules()
    if not missing:
        return True

    log("Не хватает пакетов: %s" % ", ".join(missing))
    if not auto_install:
        return False

    try:
        REQUIREMENTS_FILE.write_text(
            "\n".join(sorted(REQUIRED_MODULES.values())) + "\n",
            encoding="utf-8")
    except OSError:
        pass

    log("Устанавливаю локальные зависимости (один раз, нужен интернет pip)…")
    for requirement in missing:
        command = resolve_python() + ["-m", "pip", "install",
                                      "--disable-pip-version-check", requirement]
        log("  %s" % " ".join(command))
        try:
            subprocess.run(command, check=False,
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                           **_hidden_subprocess_kwargs())
        except OSError as exc:
            log("Ошибка запуска pip: %s" % exc)

    return not missing_modules()


# ---------------------------------------------------------------------------
# Распознавание речи: faster-whisper (локальная модель, CPU int8)
# ---------------------------------------------------------------------------

class Recognizer:
    def __init__(self):
        self.model = None
        self.load_error = ""
        self._lock = threading.Lock()

    def load(self):
        """Загрузка модели в фоне: сервис сразу отвечает IDLE/READY."""
        try:
            from faster_whisper import WhisperModel  # noqa: WPS433

            log("Загружаю модель faster-whisper '%s' из %s (первый раз - скачивание)" % (
                WHISPER_MODEL, MODEL_DIR))
            self.model = WhisperModel(
                WHISPER_MODEL,
                device="cpu",
                compute_type="int8",
                download_root=str(MODEL_DIR),
                local_files_only=not _allow_download(),
            )
            log("Модель распознавания готова")
        except Exception as exc:  # noqa: BLE001
            self.load_error = str(exc)
            log("Модель не загружена: %s" % exc)

    def reset(self):
        """Повторная попытка загрузки (например, после установки пакетов)."""
        with self._lock:
            self.model = None
            self.load_error = ""

    def recognize(self, audio):
        """audio - float32 numpy-массив 16 кГц, в диапазоне [-1, 1]."""
        if audio is None or len(audio) < int(SAMPLE_RATE * 0.3):
            return ""

        if self.model is None:
            return ""

        try:
            # Артефакты whisper «диспетчер» -> «дистпетчер/дистпечер/дист петчер»,
            # «Волгодонская» -> «волгадонская» — нормализуем перед регламентом.
            meta = _trip_meta()
            dep = meta["departure_station"]
            arrival = meta["arrival_station"] or "станция назначения"
            num = meta["train_number"]
            prompt = (
                "Диспетчер, дежурный по станции %s. Машинист тепловоза ТУ десять М, "
                "поезд %s, просит разрешение на отправление со станции %s до станции %s."
                % (dep, num or "номер", dep, arrival)
            )
            segments, _info = self.model.transcribe(
                audio,
                language="ru",
                beam_size=5,
                vad_filter=False,
                condition_on_previous_text=False,
                temperature=0.0,
                initial_prompt=prompt,
            )
            text = " ".join(seg.text.strip() for seg in segments).strip()
            return normalize_phrases(_clean_text(text))
        except Exception as exc:  # noqa: BLE001
            log("Ошибка распознавания: %s" % exc)
            return ""


def _allow_download():
    """Скачивание модели допустимо только при первом подготовлении (setup)."""
    return os.environ.get("RADIO_DSP_ALLOW_DOWNLOAD", "1") != "0"


def _clean_text(text):
    text = (text or "").strip()
    # Убираем типичные артефакты распознавания и лишние пробелы
    text = re.sub(r"\s+", " ", text)
    text = text.strip(" .,!-—")
    return text


def _speech_clean(text):
    """Нормализация обозначений перед TTS (чтобы не звучало «ТЭ-У-десять»)."""
    text = str(text or "")
    text = re.sub(r"(?i)тэ[\s\-–—]*у[\s\-–—]*десять\w*", "ТУ десять М", text)
    text = re.sub(r"(?i)тэ[\s\-–—]*у[\s\-–—]*10\w*", "ТУ десять М", text)
    text = re.sub(r"(?i)\bтэ[\s\-–—]*у\b", "ТУ", text)
    text = re.sub(r"(?i)\bТУ10М\b", "ТУ десять М", text)
    return text


def _trip_meta(train=None):
    """Параметры рейса: из trip_session.json (лаунчер) и живой телеметрии."""
    session = read_json(TRIP_SESSION_FILE)
    if not isinstance(session, dict):
        session = {}
    live = train if isinstance(train, dict) else {}

    def pick(*keys, default=""):
        for src in (live, session):
            for key in keys:
                value = src.get(key)
                if value not in (None, ""):
                    return value
        return default

    def pick_float(key, default):
        try:
            value = pick(key, default=default)
            return float(value) if value not in (None, "") else float(default)
        except (TypeError, ValueError):
            return float(default)

    return {
        "train_number": str(pick("train_number", "train_no", default="")).strip(),
        "departure_station": str(pick("departure_station", "station",
                                      default="Волгодонская")).strip() or "Волгодонская",
        "arrival_station": str(pick("arrival_station", default="")).strip(),
        "target_distance_m": pick_float("target_distance_m", 2500.0),
        "approach_distance_m": pick_float("approach_distance_m", 800.0),
        "approach_speed_kmh": pick_float("approach_speed_kmh", 20.0),
    }


# Частые искажения whisper на коротких докладах по рации
_PHRASE_FIXES = [
    (r"дис\s*т\s*пе\w*ч\w*", "диспетчер"),
    (r"дисп\w*чер", "диспетчер"),
    (r"волгадонск\w*", "волгодонская"),
    (r"волго\s*донск\w*", "волгодонская"),
    (r"волгодонск\w*", "волгодонская"),
    (r"тэ\s*у\s*дес\w*", "ту десять"),
    (r"тэ[\s\-–—]*у[\s\-–—]*десять\w*", "ту десять"),
    (r"на\s+следовани\w*", "на следование"),
]


def normalize_phrases(text):
    text = (text or "").lower()
    for pattern, replacement in _PHRASE_FIXES:
        text = re.sub(pattern, replacement, text)
    return text


# ---------------------------------------------------------------------------
# Синтез речи: локальная нейросеть Silero TTS v4_ru (aidar — инструктор,
# xenia — ДСП), наложение полосового фильтра железнодорожной радиостанции
# (300...3400 Гц) и лёгкого шумового фона рации. Звук воспроизводится
# напрямую через sounddevice.play(blocking=True) на устройство вывода по
# умолчанию: системный SAPI5 в отсоединённом фоновом процессе падал
# (0x8004503A) и ДСП «молчал».
# ---------------------------------------------------------------------------

TTS_DIR = SCRIPT_DIR / "models" / "tts"
TTS_SAMPLE_RATE = 48000      # модель v4_ru отдаёт 48 кГц
TTS_SPEAKERS = {"instructor": "aidar", "dsp": "xenia"}
TTS_SPEAKER = "aidar"        # обратная совместимость для внешних вызовов
RADIO_BAND_LOW = 300.0       # нижняя частота полосы радиостанции, Гц
RADIO_BAND_HIGH = 3400.0     # верхняя частота полосы радиостанции, Гц
RADIO_NOISE_LEVEL = 0.004    # запасной уровень фона, если речь тихая

# Ollama локальна; генерации даём время загрузить модель, а правила остаются
# резервным ответом при недоступности сервера или ошибке запроса.
OLLAMA_DEFAULT_HOST = "http://localhost:11434"
LLM_TIMEOUT_SEC = max(3.0, min(30.0, float(os.environ.get("MAGISTRAL_LLM_TIMEOUT", "15"))))
LLM_HISTORY_LIMIT = 8
PTT_TAIL_SEC = 0.4


def ollama_model_name():
    """Возвращает выбранную модель Ollama или None без сетевого ожидания."""
    if os.environ.get("MAGISTRAL_LLM_DISABLE") == "1":
        return None
    base = os.environ.get("OLLAMA_HOST", OLLAMA_DEFAULT_HOST).rstrip("/")
    try:
        host_port = base.split("//", 1)[-1].split("/", 1)[0]
        host, _, port = host_port.partition(":")
        with socket.create_connection((host or "127.0.0.1", int(port or 11434)), timeout=0.15):
            pass
        with urllib.request.urlopen(base + "/api/tags", timeout=0.6) as response:
            models = json.loads(response.read().decode("utf-8", "ignore")).get("models", [])
        names = [str(item.get("name", "")) for item in models if item.get("name")]
        requested = os.environ.get("MAGISTRAL_LLM_MODEL", "qwen2.5:3b").strip()
        if requested in names:
            return requested
        found = next((name for name in names if "qwen" in name.lower()), None)
        if found:
            log("OLLAMA model fallback: requested=%s selected=%s" % (requested, found))
            return found
        if names:
            log("OLLAMA model fallback: requested=%s selected=%s" % (requested, names[0]))
            return names[0]
        log("OLLAMA API готова, но локальные модели не установлены")
        return None
    except Exception as exc:
        log("OLLAMA unavailable: host=%s error=%s" % (base, exc))
        return None


def _telemetry_context(train):
    """Стабильная короткая сводка для промпта без выдумывания отсутствующих данных."""
    t = train or {}
    def pressure(key):
        value = t.get(key)
        return "нет данных" if value is None else "%.1f кгс/см²" % (float(value or 0) * 10)
    battery = "ВКЛ" if t.get("battery_on", t.get("mass_on")) is True else (
        "ВЫКЛ" if t.get("battery_on", t.get("mass_on")) is False else "нет данных")
    voltage = t.get("battery_voltage")
    throttle = t.get("km_thrust_pos", 0) or t.get("km_brake_pos", 0) or t.get("throttle", "нет данных")
    meta = _trip_meta(t)
    train_no = meta["train_number"] or "не указан"
    arrival = meta["arrival_station"] or "станция назначения"
    return ("ТУ10М-001; станция отправления %s; станция назначения %s; поезд №%s; "
            "табельный номер 1408. "
            "Телеметрия: АБ напряжение=%s, АБ=%s, дизель=%s, обороты=%.0f об/мин, " % (
                meta["departure_station"], arrival, train_no,
                "нет данных" if voltage is None else "%s В" % voltage, battery,
                "РАБОТА" if t.get("diesel_running") else "СТОП", float(t.get("diesel_rpm", 0) or 0)) +
            ("ГР=%s, ТМ=%s, ТЦ=%s, ЭПК=%s, КЛУБ-У=%s, реверс=%s, контроллер=%s, скорость=%.1f км/ч." % (
                pressure("main_res_mpa"), pressure("brake_line_mpa"), pressure("brake_cyl_mpa"),
                "ВКЛ" if t.get("epk_armed", t.get("epk_on", False)) else "ВЫКЛ",
                "ВКЛ" if t.get("klub_powered", False) else "ВЫКЛ", t.get("direction", "нет данных"), throttle,
                float(t.get("speed_kmh", 0) or 0))))


def _station_key(name):
    """Ключевое слово станции для распознавания доклада (Волгодонская -> волгодон)."""
    value = (name or "").lower().replace("ё", "е").strip()
    word = value.split()[-1] if value.split() else value
    return word[:8]


def _dsp_report_complete(recognized, train=None):
    """Проверка обязательных реквизитов доклада перед подтверждением разрешения."""
    text = (recognized or "").lower().replace("ё", "е")
    meta = _trip_meta(train)
    train_no = meta["train_number"]
    station_key = _station_key(meta["departure_station"])
    has_train = (not train_no) or bool(
        re.search(r"(?:поезд\s*)?%s\b" % re.escape(train_no.lower()), text))
    has_station = bool(station_key and re.search(station_key, text)) or \
        bool(re.search(r"волгодон\w*", text))
    has_ready = any(word in text for word in ("готов", "готовы", "готовность"))
    return has_train and has_station and has_ready


def _llm_system(role):
    meta = _trip_meta()
    dep = meta["departure_station"]
    arrival = meta["arrival_station"] or "станция назначения"
    num = meta["train_number"] or "без номера"
    if role == "instructor":
        return ("Ты живой и спокойный машинист-инструктор тренажёра ТУ10М. "
                "Отвечай по-русски естественно, на ты, двумя или тремя короткими предложениями, "
                "без списков, скобок, кавычек, сокращений и технических символов, чтобы текст чисто звучал в TTS. "
                "Тепловоз называй «ТУ десять М» или «тепловоз ТУ десять М», никогда не говори «ТЭ-У-десять». "
                "Не выдумывай системы и показания: если данных нет, прямо скажи об этом. "
                "Поезд №%s следует со станции %s до станции %s; не путай отправление с прибытием. "
                "В нашем тренажёре холодный пуск такой: включи тумблер Масса, затем ЭСУД, Приборы и Управление, "
                "после этого нажми кнопку Пуск. Для приборов безопасности включи ЭПК и КЛУБ-У. "
                "Если ЭПК включён, но не взведён, тяга заблокирована - подтверди бдительность клавишей C (РБ). "
                "При подготовке тормозов кран 395 переведи во второе положение для зарядки тормозной магистрали, а кран 254 - на отпуск локомотивного тормоза. "
                "Для остановки сбрось контроллер в ноль и нажми кнопку Стоп. "
                "Для трогания переведи реверсор вперёд клавишей W, отпусти тормоза и плавно набирай позиции контроллера клавишей A. "
                "Учитывай текущую телеметрию и называй один ближайший безопасный шаг." % (num, dep, arrival))
    return ("Ты дежурный по станции (ДСП) %s. Принимаешь доклады машиниста строго "
            "по Регламенту переговоров РЖД и даёшь разрешение на отправление со станции %s "
            "до станции %s. Говори строго по регламенту РЖД, коротко, 1–2 предложения. "
            "Проверяй в докладе поезд №%s, станцию %s и готовность. "
            "Ты разрешаешь именно отправление со станции %s в сторону станции %s; не поздравляй "
            "с прибытием и не называй отправление прибытием. "
            "Неполный доклад вежливо попроси повторить по регламенту. Разрешение давай только при полном докладе и готовом локомотиве." %
            (dep, dep, arrival, num, dep, dep, arrival))


def llm_reply(role, recognized, train, history):
    """Один короткий вызов Ollama. Любая ошибка возвращает None мгновенно."""
    model = ollama_model_name()
    if not model:
        return None
    base = os.environ.get("OLLAMA_HOST", OLLAMA_DEFAULT_HOST).rstrip("/")
    messages = [{"role": "system", "content": _llm_system(role) + "\n" + _telemetry_context(train)}]
    messages.extend(history[-LLM_HISTORY_LIMIT:])
    messages.append({"role": "user", "content": recognized or "(передача неразборчива)"})
    request = urllib.request.Request(base + "/api/chat", data=json.dumps({
        "model": model, "messages": messages, "stream": False,
        "keep_alive": "30m",
        "options": {"temperature": 0.25, "num_predict": 180},
    }).encode("utf-8"), headers={"Content-Type": "application/json"})
    try:
        with urllib.request.urlopen(request, timeout=LLM_TIMEOUT_SEC) as response:
            body = json.loads(response.read().decode("utf-8", "ignore"))
        if not isinstance(body, dict):
            return None
        text = str((body.get("message") or {}).get("content", "")).strip()
        text = re.sub(r"<think\b[^>]*>.*?</think\s*>", "", text,
                      flags=re.IGNORECASE | re.DOTALL).strip()
        text = re.sub(r"</?think\b[^>]*>", "", text, flags=re.IGNORECASE).strip()
        return (text, model) if text else None
    except (OSError, ValueError, urllib.error.URLError, TimeoutError) as exc:
        log("OLLAMA generation failed: model=%s error=%s" % (model, exc))
        return None


def llm_or_rules(role, recognized, train, history):
    """LLM с безопасной валидацией ДСП и мгновенным fallback на правила."""
    fallback = build_instructor_reply(recognized, train) if role == "instructor" else build_reply(recognized, train)
    # Неготовый локомотив: ДСП отвечает строго по правилам (перечисляет
    # конкретные невыполненные пункты подготовки), без вольного текста LLM.
    if role == "dsp" and fallback[2] == "not_ready":
        return fallback
    meta = _trip_meta(train)
    dep = meta["departure_station"]
    arrival = meta["arrival_station"] or "станция назначения"
    num = meta["train_number"] or "без номера"
    if role == "dsp" and fallback[1] and not _dsp_report_complete(recognized, train):
        sample = ("Дежурный по станции %s, поезд %s, тепловоз ТУ десять М готов "
                  "к отправлению, прошу разрешения." % (dep, num))
        return ("Дежурный по станции %s. Повторите доклад по регламенту по образцу: «%s»" %
                (dep, sample), False, "repeat")
    result = llm_reply(role, recognized, train, history)
    if not result:
        log("PIPELINE ollama: role=%s unavailable/timeout; use safe rules fallback" % role)
        return fallback
    text, model = result
    text = _speech_clean(text)
    log("PIPELINE ollama: role=%s model=%s answer=%s" % (role, model, ascii(text)))
    if role == "dsp":
        normalized = text.lower().replace("ё", "е")
        rule_text, rule_clear, rule_category = fallback
        station_key = _station_key(dep)
        num_ok = (not meta["train_number"]) or (meta["train_number"].lower() in normalized)
        depart_ok = any(word in normalized for word in ("отправлен", "следование", "следовать", "разрешаю"))
        arrival_confusion = ("прибытием" in normalized or "прибытие" in normalized)
        required = (num_ok and (station_key in normalized or "волгодон" in normalized)
                    and depart_ok and arrival in normalized and not arrival_confusion)
        # Нейросеть не может самостоятельно выдать разрешение в обход правил
        # и не должна путать отправление с прибытием.
        if rule_clear and required:
            return text, True, "cleared_llm"
        if not rule_clear:
            return text, False, "not_ready_llm" if rule_category == "not_ready" else "repeat_llm"
        return fallback
    return text, False, "instructor_llm"


def radio_effect(audio, sample_rate):
    """Полосовой фильтр 300...3400 Гц + лёгкий шумовой фон рации, как у
    железнодорожной радиостанции. Возвращает float32-массив той же длины."""
    import numpy as np  # noqa: WPS433

    x = np.asarray(audio, dtype=np.float32)

    # Полоса радиостанции: прямой FFT-фильтр с крутыми склонами (без
    # внешних библиотек, устойчиво на любой длине фразы).
    n = len(x)
    spectrum = np.fft.rfft(x)
    freqs = np.fft.rfftfreq(n, d=1.0 / sample_rate)

    lo, hi = RADIO_BAND_LOW, RADIO_BAND_HIGH
    # Склоны Баттерворта 16-го порядка: вне полосы подавление ~ -100 дБ
    gain = 1.0 / np.sqrt(1.0 + (lo / np.maximum(freqs, 1.0)) ** 32)
    gain *= 1.0 / np.sqrt(1.0 + (freqs / hi) ** 32)
    # Полоса пропускания ровная до единицы
    band = (freqs >= lo) & (freqs <= hi)
    gain[band] = 1.0

    x = np.fft.irfft(spectrum * gain, n=n).astype(np.float32)

    # Лёгкое «продавливание» динамика рации: мягкое насыщение
    x = np.tanh(x * 1.4).astype(np.float32)

    # Фоновый шум эфира: узкополосный шум (используем тот же фильтр по
    # спектру) с плавным фронтом, чтобы не было щелчков. Уровень считается
    # от громкости речи, чтобы не «зашумливать» фразу.
    rng = np.random.default_rng(20261205)
    noise = rng.standard_normal(n).astype(np.float32)
    noise_spectrum = np.fft.rfft(noise) * gain
    noise = np.fft.irfft(noise_spectrum, n=n).astype(np.float32)
    noise_peak = float(np.abs(noise).max()) if len(noise) else 0.0
    speech_rms = float(np.sqrt(np.mean(np.square(x)))) if len(x) else 0.0
    noise_rms = max(0.0005, speech_rms * 0.05)
    if noise_peak > 1e-6:
        noise *= noise_rms / float(np.sqrt(np.mean(np.square(noise))))
    x = x + noise

    # Выравнивание уровня: речь разборчивая, но без перегруза
    rms = float(np.sqrt(np.mean(np.square(x)))) if len(x) else 0.0
    if rms > 1e-6:
        x = x * (0.08 / rms)
    peak = float(np.abs(x).max()) if len(x) else 0.0
    if peak > 0.95:
        x = x * (0.95 / peak)

    # Плавные фронты 15 мс: без щелчков в начале и конце передачи
    fade = int(sample_rate * 0.015)
    if fade > 1 and len(x) > 2 * fade:
        ramp = np.linspace(0.0, 1.0, fade, dtype=np.float32)
        x[:fade] *= ramp
        x[-fade:] *= ramp[::-1]
    return x


class Speaker:
    def __init__(self):
        self.engine = "none"
        self.voice_name = ""
        self.error = ""
        self._model = None
        self._torch = None
        self._lock = threading.Lock()
        TTS_DIR.mkdir(parents=True, exist_ok=True)

    def load(self):
        """Загрузка Silero TTS (офлайн: модель лежит в deploy\\ai\\models\\tts
        и скачивается один раз). Возвращает True при успехе."""
        if self._model is not None:
            return True
        try:
            import torch  # noqa: WPS433

            # torch.hub кладёт репозиторий и веса в TTS_DIR. Если кэш уже
            # есть - грузим строго локально; в офлайн-режиме сеть не трогаем.
            os.environ["TORCH_HOME"] = str(TTS_DIR)
            local_repo = TTS_DIR / "hub" / "snakers4_silero-models_master"
            if local_repo.is_dir():
                model, _ = torch.hub.load(
                    repo_or_dir=str(local_repo),
                    source="local",
                    model="silero_tts",
                    language="ru",
                    speaker="v4_ru",
                    verbose=False)
            elif _allow_download():
                model, _ = torch.hub.load(
                    repo_or_dir="snakers4/silero-models",
                    model="silero_tts",
                    language="ru",
                    speaker="v4_ru",
                    trust_repo=True,
                    verbose=False)
            else:
                raise RuntimeError("модель Silero TTS не найдена, загрузка запрещена")
            model.to(torch.device("cpu"))
            self._torch = torch
            self._model = model
            self.engine = "silero"
            self.voice_name = "/".join("%s=%s" % item for item in TTS_SPEAKERS.items())
            log("Синтез речи: Silero TTS v4_ru, голоса %s" % self.voice_name)
            return True
        except Exception as exc:  # noqa: BLE001
            self.error = str(exc)
            log("Silero TTS не загрузился: %s" % exc)
            return False

    def synthesize(self, text, role="dsp"):
        """Синтез фразы с эффектом рации. Возвращает float32 48 кГц или None."""
        if not self.load():
            return None
        try:
            import numpy as np  # noqa: WPS433

            with self._lock:
                audio = self._model.apply_tts(text=_speech_clean(text),
                                              speaker=TTS_SPEAKERS.get(role, TTS_SPEAKER),
                                              sample_rate=TTS_SAMPLE_RATE)
            if hasattr(audio, "detach"):
                audio = audio.detach().cpu().numpy()
            audio = np.asarray(audio, dtype=np.float32)
            if role == "dsp":
                # Короткие щелчки тангенты до и после эфирной реплики.
                click_rate = TTS_SAMPLE_RATE
                duration = 0.035
                count = int(click_rate * duration)
                t = np.arange(count, dtype=np.float32) / click_rate
                click = (0.10 * np.exp(-t * 95.0) *
                         (np.sin(2 * np.pi * 1450 * t) +
                          0.35 * np.sin(2 * np.pi * 2350 * t))).astype(np.float32)
                gap = np.zeros(int(click_rate * 0.055), dtype=np.float32)
                audio = np.concatenate((click, gap, audio, gap, click[::-1]))
            return radio_effect(audio, TTS_SAMPLE_RATE)
        except Exception as exc:  # noqa: BLE001
            log("Silero TTS не синтезировал фразу: %s" % exc)
            return None

    def say(self, text, role="dsp"):
        if not text:
            return False

        log("PIPELINE tts-start: role=%s text=%s" % (role, ascii(text)))
        audio = self.synthesize(text, role)
        if audio is None:
            ok = self.say_windows_tts(text)
            log("PIPELINE tts-playback: role=%s engine=windows result=%s" % (role, ok))
            return ok
        try:
            import sounddevice as sd  # noqa: WPS433
            # Голос инструктора чуть медленнее, ДСП — собранный и быстрый.
            rate = int(TTS_SAMPLE_RATE * (0.93 if role == "instructor" else 1.06))
            sd.play(audio, rate, blocking=True)
            log("PIPELINE tts-playback: role=%s engine=silero rate=%d result=ok" % (role, rate))
            return True
        except Exception as exc:  # noqa: BLE001
            log("Не удалось воспроизвести голос ДСП: %s" % exc)
            ok = self.say_windows_tts(text)
            log("PIPELINE tts-playback: role=%s engine=windows result=%s" % (role, ok))
            return ok

    def say_windows_tts(self, text):
        """Неблокирующий резервный TTS Windows, если Silero недоступен."""
        escaped = _speech_clean(text).replace("'", "''")
        script = (
            "Add-Type -AssemblyName System.Speech; "
            "$s=New-Object System.Speech.Synthesis.SpeechSynthesizer; "
            "$s.Speak('%s'); $s.Dispose()" % escaped
        )
        try:
            subprocess.Popen(
                ["powershell.exe", "-NoProfile", "-WindowStyle", "Hidden",
                 "-ExecutionPolicy", "Bypass", "-Command", script],
                stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                **_hidden_subprocess_kwargs())
            log("Стартовал Windows TTS fallback")
            return True
        except Exception as exc:  # noqa: BLE001
            log("Windows TTS fallback недоступен: %s" % exc)
            return False

    def say_wav(self, path):
        """Воспроизводит готовую WAV-озвучку, если она существует."""
        try:
            import numpy as np  # noqa: WPS433
            import sounddevice as sd  # noqa: WPS433
            with wave.open(str(path), "rb") as wav:
                frames = wav.readframes(wav.getnframes())
                channels = wav.getnchannels()
                rate = wav.getframerate()
                width = wav.getsampwidth()
            dtype = {1: np.int8, 2: np.int16, 4: np.int32}.get(width)
            if dtype is None:
                return False
            audio = np.frombuffer(frames, dtype=dtype)
            if channels > 1:
                audio = audio.reshape(-1, channels)
            sd.play(audio, rate, blocking=True)
            return True
        except Exception as exc:  # noqa: BLE001
            log("WAV-озвучка не воспроизведена: %s" % exc)
            return False


# ---------------------------------------------------------------------------
# Регламент переговоров ЦДП/ДСП
# ---------------------------------------------------------------------------

STATION_PATTERNS = [
    r"волгодонск", r"волгадонск", r"волго-?донск",
    r"станци[яи]", r"станция",
]
CALL_PATTERNS = [
    r"диспетчер", r"диспетчерск", r"дежурн", r"дсп\b",
    r"станц", r"волгодонск",
]
REQUEST_PATTERNS = [
    r"разреш", r"прос(и|ить)", r"прошу", r"можно", r"вход",
    r"отправ", r"отправл", r"следова", r"поездн", r"прием", r"приём",
    r"готов", r"выезд", r"движен",
]


def _any(patterns, text):
    return any(re.search(pattern, text) for pattern in patterns)


# Минимальная длительность записи, которую вообще подаём в распознавание
MIN_SPEECH_SEC = 0.3
# Пиковая амплитуда ниже - запись считается тишиной (нет микрофона/не говорили)
SILENCE_PEAK = 0.01


def describe_audio(audio):
    """Короткое описание записи: длительность, пик, средняя громкость."""
    try:
        import numpy as np  # noqa: WPS433

        peak = float(np.max(np.abs(audio))) if len(audio) else 0.0
        rms = float(np.sqrt(np.mean(np.square(audio)))) if len(audio) else 0.0
    except Exception:  # noqa: BLE001
        peak = rms = 0.0
    return len(audio) / float(SAMPLE_RATE), peak, rms


def _digit_to_words_speed(speed):
    """Скорость словами для регламента (20, 40, 60, 80)."""
    words = {20: "двадцати", 40: "сорока", 60: "шестидесяти", 80: "восьмидесяти"}
    return words.get(int(speed), str(int(speed)))


def _preparation_hints(train):
    """Что именно не готово - короткие подсказки, которые проговаривает ДСП."""
    hints = []
    if not train.get("diesel_running"):
        hints.append("дизель не запущен")
    elif float(train.get("diesel_rpm", 0)) <= 500:
        hints.append("обороты дизеля не вышли на холостой ход")
    if not train.get("brakes_charged"):
        hints.append("тормозная магистраль не заряжена краном 395 и не отпущен кран 254")
    if not train.get("klub_setup"):
        hints.append("КЛУБ-У не настроен - введите поездные характеристики клавишей «Л» и подтвердите «ВК»")
    if train.get("epk_on") and not train.get("epk_armed"):
        hints.append("ЭПК не взведён — подтвердите бдительность клавишей C (РБ)")
    if not train.get("checklist_done"):
        hints.append("чек-лист подготовки к рейсу не пройден")
    return hints


def _spoken_hints(hints):
    """Перечисление для озвучки: «А; Б; В» - паузы вместо «и/а»."""
    return "; ".join(hints)


def build_reply(recognized, train):
    """Возвращает (текст ДСП для озвучки, dsp_cleared, категория ответа).

    Категории: not_ready, repeat, cleared. Пустой/неразборчивый текст всегда
    получает голосуемый ответ (repeat): молчать ДСП не должен - машинист
    обязан слышать обратную связь рации.
    """
    text = (recognized or "").lower().replace("ё", "е")
    text = re.sub(r"[^а-яa-z0-9\s\-]", " ", text)
    text = re.sub(r"\s+", " ", text).strip()

    ready = bool(train.get("diesel_running")) and float(train.get("diesel_rpm", 0)) > 500 \
        and bool(train.get("brakes_charged")) and bool(train.get("klub_setup")) \
        and bool(train.get("checklist_done"))

    meta = _trip_meta(train)
    station = meta["departure_station"]
    arrival = meta["arrival_station"] or "станция назначения"
    train_no = meta["train_number"]
    speed = _digit_to_words_speed(train.get("speed_limit_kmh", 20))

    # --- 1. Локомотив не готов к следованию (приоритет регламента) --------
    if not ready:
        hints = _preparation_hints(train)
        reply = (
            "Машинист тепловоза, дежурный по станции %s. "
            "Локомотив к следованию не готов. " % station
        )
        if hints:
            reply += "Завершите подготовку: %s. После этого вызовите меня повторно." % _spoken_hints(hints)
        else:
            reply += "Завершите подготовку локомотива и вызовите меня повторно."
        return reply, False, "not_ready"

    # --- 2. Регламент нарушен: нет обращения, цели или номера поезда --------
    has_call = (_any(CALL_PATTERNS, text) or _any(STATION_PATTERNS, text))
    has_request = _any(REQUEST_PATTERNS, text)
    has_train = (not train_no) or bool(
        re.search(r"(?:поезд\s*)?%s\b" % re.escape(train_no.lower()), text))
    sample = ("Дежурный по станции %s, поезд %s, тепловоз ТУ десять М готов "
              "к отправлению, прошу разрешения." % (station, train_no or "номер"))

    # Пусто или неразборчиво (для whisper: «раз раз», «пшш», шум в кабине).
    # Одиночные 1-2 буквы/звуки не считаем осмысленным докладом.
    if len(text) < 3:
        reply = ("Дежурный по станции %s. Вас не понял, повторите вызов по "
                 "регламенту по образцу: %s" % (station, sample))
        return reply, False, "repeat"

    # Обращение к ДСП/станции есть, а цели - нет: вежливый повтор
    if has_call and not has_request:
        reply = (
            "Машинист, дежурный по станции %s. Понял вас, цель вызова не указана. "
            "Повторите доклад по образцу: %s" % (station, sample)
        )
        return reply, False, "repeat"

    # Нет обращения к ДСП/станции (например, просто «разрешите отправление»)
    if not has_call:
        reply = (
            "Машинист, дежурный по станции %s. Вызов принят не по регламенту. "
            "Повторите доклад: назовите станцию, номер поезда и цель вызова. "
            "Образец: %s" % (station, sample)
        )
        return reply, False, "repeat"

    # Не назван номер поезда: единое требование для правил и LLM-валидации.
    if not has_train:
        reply = (
            "Машинист, дежурный по станции %s. В докладе не указан номер поезда. "
            "Повторите по образцу: %s" % (station, sample)
        )
        return reply, False, "repeat"

    # --- 3. Готов, номер поезда и вызов по регламенту: разрешаем отправление --
    reply = (
        "Машинист тепловоза ТУ десять М, дежурный по станции %s. "
        "Разрешаю отправление со станции %s до станции %s: маршрут открыт, "
        "входной светофор Н открыт, скорость не более %s километров в час. "
        "Счастливого пути."
        % (station, station, arrival, speed)
    )
    return reply, True, "cleared"


def build_instructor_reply(recognized, train):
    """Ответ опытного инструктора по эксплуатации тепловоза ТУ10М-001."""
    text = (recognized or "").lower().replace("ё", "е")
    meta = _trip_meta(train)
    context = ("Задание: станция %s, станция назначения %s, поезд %s, "
               "табельный номер машиниста 1408. " % (
                   meta["departure_station"],
                   meta["arrival_station"] or "станция назначения",
                   meta["train_number"] or "без номера"))
    if not text.strip():
        return context + "Инструктор на связи по ТУ10М-001. Повторите вопрос.", False, "instructor_repeat"
    advice = []
    # Главная причина несбора схемы тяги при включённом, но невзведённом ЭПК.
    if train.get("epk_on") and not train.get("epk_armed"):
        advice.append("ЭПК включён, но не взведён - тяга заблокирована. Подтвердите бдительность клавишей C (РБ), затем повторите набор позиций")
    if not train.get("diesel_running"):
        advice.append("Проверьте реверсивную рукоятку и положение контроллера, затем выполните запуск дизеля по чек-листу")
    if not train.get("klub_setup"):
        advice.append("Настройте КЛУБ-У: введите номер и параметры поезда, направление и подтвердите ввод")
    if not train.get("brakes_charged"):
        advice.append("Зарядите тормозную магистраль краном 395 и отпустите локомотивный тормоз краном 254")
    if any(k in text for k in ("тормоз", "кран", "давлен")):
        advice.append("Кран 395 переведите во второе положение для зарядки тормозной магистрали, кран 254 - на отпуск локомотивного тормоза; после стабилизации давления можно включать тягу")
    if any(k in text for k in ("контроллер", "тяга", "схем", "не едет", "скорост")):
        advice.append("Проверьте, взведён ли ЭПК (подтвердите бдительность клавишей C), направление реверсора и отпущенные тормоза, затем перемещайте контроллер плавно")
    if not advice:
        advice.append("Действуйте по чек-листу ТУ10М-001: проверьте питание, запустите дизель, настройте КЛУБ-У и зарядите тормозную магистраль кранами 395 и 254")
    return context + "Инструктор: " + ". ".join(advice) + ".", False, "instructor"


# ---------------------------------------------------------------------------
# Запись с микрофона: постоянный поток, копится только при нажатой тангенте
# ---------------------------------------------------------------------------

# ---------------------------------------------------------------------------
# Вход: перебор всех каналов ME6S (MME, DirectSound, WASAPI и т.д.)
# ---------------------------------------------------------------------------

MIC_NAME_HINT = "me6s"       # основной микрофон кабины
MIC_PROBE_SEC = 0.25         # длительность контрольной записи канала
MIC_PROBE_TRIES = 2          # число контрольных записей до выбора канала
MIC_CANDIDATES_MAX = 8       # сколько лучших каналов проверять «в стойке»
MIC_PREFERRED_HINT = "3- me6s"  # рабочий вход кабины (индекс плавали в Windows)
MIC_PREFERRED_RATE = 44100   # частота, на которой этот вход проверен в бою
MIC_START_DEADLINE_SEC = 2.5 # бюджет времени на выбор канала при старте


def describe_input_devices():
    """Все входные устройства sounddevice - строкой в журнал."""
    try:
        import sounddevice as sd  # noqa: WPS433

        rows = []
        for index, dev in enumerate(sd.query_devices()):
            if dev.get("max_input_channels", 0) > 0:
                rows.append("[%d] %s (sr %d)"
                            % (index, dev.get("name", "?"),
                               int(dev.get("default_samplerate", 0))))
        return "; ".join(rows)
    except Exception as exc:  # noqa: BLE001
        return "список устройств недоступен: %s" % exc


def mic_candidates():
    """Кандидаты - только входы реального микрофона кабины ME6S (подстрока
    имени, регистр не важен): WASAPI, DirectSound, MME и другие hostapi.
    Чужие входы (устройство по умолчанию, Bluetooth-гарнитура, виртуальные
    кабели VB-Audio) могут отдавать нули или мусор и не выбираются.
    Возвращает список индексов: сначала WASAPI (2), затем DirectSound (1),
    затем MME (0)."""
    import sounddevice as sd  # noqa: WPS433

    devices = sd.query_devices()
    hints = [index for index, dev in enumerate(devices)
             if dev.get("max_input_channels", 0) > 0
             and MIC_NAME_HINT in dev["name"].lower()]

    # Сначала рабочий вход кабины "3- ME6S" на родной частоте 44100: он
    # проверен в бою, и его проба обычно сразу подтверждает голос. Затем
    # остальные входы ME6S по preferнению hostapi (WASAPI 2, DirectSound 1,
    # MME 0).
    def preferred(index):
        return (MIC_PREFERRED_HINT in devices[index]["name"].lower()
                and int(devices[index].get("default_samplerate", 0)) == MIC_PREFERRED_RATE)

    hints.sort(key=lambda i: (not preferred(i), -int(devices[i].get("hostapi", 0))))
    return hints


def input_rates(index):
    """Частоты для пробы входа: родная, затем 48000/44100. 16000 проверяется
    последним и только если родная частота не 16000: рабочий канал ME6S -
    44100/48000, и перебор 16000 лишь удлиняет старт."""
    import sounddevice as sd  # noqa: WPS433

    native = int(sd.query_devices(index).get("default_samplerate", 0))
    rates = [native] if native else []
    if (MIC_PREFERRED_HINT in sd.query_devices(index).get("name", "").lower()
            and MIC_PREFERRED_RATE not in rates):
        rates.insert(0, MIC_PREFERRED_RATE)
    for rate in (48000, 44100):
        if rate not in rates:
            rates.append(rate)
    if rates and rates[0] == 16000:
        return rates
    if 16000 not in rates:
        rates.append(16000)
    return rates


def test_input(index, seconds=MIC_PROBE_SEC, rate=None):
    """Непрерывная проба входа: несколько коротких записей, возвращает
    максимальный пик. У ME6S драйвер сначала отдаёт тишину, поэтому одной
    пробы мало."""
    import sounddevice as sd  # noqa: WPS433
    import numpy as np  # noqa: WPS433

    dev = sd.query_devices(index)
    channels = max(1, min(2, int(dev["max_input_channels"])))
    if rate is None:
        rate = int(dev["default_samplerate"]) or SAMPLES_PER_SEC
    rate = int(rate)

    best = 0.0
    for _ in range(MIC_PROBE_TRIES):
        try:
            data = sd.rec(int(rate * seconds), samplerate=rate, device=index,
                          channels=channels, dtype="float32", blocking=True)
        except Exception:  # noqa: BLE001
            break
        mono = data[:, 0] if data.ndim > 1 else data
        if len(mono):
            best = max(best, float(np.abs(mono).max()))
    try:
        sd.stop()
    except Exception:  # noqa: BLE001
        pass
    return best


def probe_input(index):
    """Контрольная запись с канала: возвращает (пик, частота) или None."""
    import sounddevice as sd  # noqa: WPS433
    import numpy as np  # noqa: WPS433

    dev = sd.query_devices(index)
    channels = max(1, min(2, int(dev["max_input_channels"])))
    rates = [int(dev["default_samplerate"])]

    for _ in range(MIC_PROBE_TRIES):
        for rate in rates:
            try:
                data = sd.rec(int(rate * MIC_PROBE_SEC), samplerate=rate,
                              device=index, channels=channels,
                              dtype="float32", blocking=True)
            except Exception:  # noqa: BLE001
                continue
            try:
                sd.stop()
            except Exception:  # noqa: BLE001
                pass
            mono = data[:, 0] if data.ndim > 1 else data
            peak = float(np.abs(mono).max()) if len(mono) else 0.0
            return peak, rate
    return None


class Recorder:
    def __init__(self):
        self.stream = None
        self.capture = False
        self.buffer = []
        self.level = 0.0
        self.error = ""
        self.device = None
        self.device_name = ""
        self.device_rate = SAMPLES_PER_SEC
        self._resample_pos = 0.0
        self._resample_tail = None
        self._probe_peak = 0.0
        self._best_input = None
        self._silent_blocks = 0
        self._reopen_tried = False

    def _open(self, index, rate=None):
        import sounddevice as sd  # noqa: WPS433

        dev = sd.query_devices(index)
        self.device_rate = int(rate or dev["default_samplerate"]) or SAMPLES_PER_SEC
        channels = max(1, min(2, int(dev["max_input_channels"])))
        self._resample_pos = 0.0
        self._resample_tail = None

        def callback(indata, frames, time_info, status):  # noqa: ARG001
            # В устройстве могут быть 2 канала: берём первый (микрофон)
            import numpy as np  # noqa: WPS433

            mono = np.copy(indata[:, 0]).astype(np.float32)
            peak = float(np.abs(mono).max()) if len(mono) else 0.0
            self.level = min(1.0, peak)
            if not self.capture:
                self._resample_tail = None
                self._resample_pos = 0.0
                return
            ratio = self.device_rate / float(SAMPLES_PER_SEC)
            if ratio <= 1.0:
                self.buffer.append(mono)
                return
            if self._resample_tail is not None:
                mono = np.concatenate((self._resample_tail, mono))
            positions = np.arange(self._resample_pos, len(mono) - 1, ratio)
            if len(positions) == 0:
                self._resample_tail = mono[-1:]
                return
            out = np.interp(positions, np.arange(len(mono)), mono).astype(np.float32)
            self.buffer.append(out)
            self._resample_pos = positions[-1] + ratio - (len(mono) - 1)
            self._resample_tail = mono[-1:]

        self.stream = sd.InputStream(
            samplerate=self.device_rate,
            device=index,
            channels=channels,
            dtype="float32",
            callback=callback,
            blocksize=1024,
        )
        self.stream.start()
        self.device = index
        self.device_name = dev.get("name", "?")

    def start(self):
        """Выбор рабочего канала микрофона ME6S: вход, который отдаёт
        наибольший живой отклик, фиксируется на всю сессию. Разные hostapi
        ME6S (WASAPI/DirectSound/MME) дают разный сигнал, а часть каналов
        открывается с нулями. Вход выбирается по непрерывной пробе и дальше
        не меняется: срыв в нули лечится переоткрытием ТОГО ЖЕ канала
        (ensure_alive), а не переключением на чужой вход."""
        try:
            import sounddevice as sd  # noqa: WPS433
            import numpy as np  # noqa: WPS433
        except Exception as exc:  # noqa: BLE001
            self.error = str(exc)
            log("Микрофон недоступен (нет sounddevice/numpy): %s" % exc)
            return False

        log("Входные устройства: %s" % describe_input_devices())

        candidates = mic_candidates()

        # Рабочий вход кабины берём первым и сразу на 44100: если он за
        # 1-2 пробы отдаёт голос, остальные (и виртуальные кабели) не
        # перебираем - старт сервиса занимает 2-3 секунды вместо 13.
        profile = {}          # index -> [(rate, peak), ...]
        chosen = working_rate = peak = None
        deadline = time.time() + MIC_START_DEADLINE_SEC

        for index in candidates:
            if profile and time.time() > deadline:
                log("Бюджет выбора канала исчерпан - остальные входы не проверяю")
                break

            name = sd.query_devices(index).get("name", "?")
            native = int(sd.query_devices(index).get("default_samplerate", 0))
            peaks = [(r, test_input(index, rate=r)) for r in input_rates(index)]
            profile[index] = peaks
            log("Проверка канала [%d] %s (родная %d Гц): %s"
                % (index, name, native,
                   ", ".join("%d Гц: %.4f" % (r, p) for r, p in peaks)))

            # peaks - список пар (частота, пик): распаковываем именно в этом
            # порядке, иначе частота и пик меняются местами и устройство
            # открывается на 16000 Гц вместо штатных 44100 Гц.
            best_rate, best_peak = max(peaks, key=lambda pr: pr[1])
            if best_peak >= SILENCE_PEAK:
                # Вход отдаёт живой голос уже при старте - фиксируем сразу.
                chosen, working_rate, peak = index, best_rate, best_peak
                log("Рабочий вход подтверждён пробой: [%d] %s на %d Гц "
                    "(пик %.4f) - фиксирую"
                    % (index, name, best_rate, best_peak))
                break

        if chosen is None:
            # Голоса при старте не было (тишина в кабине): беру вход с
            # максимальным пиком на его лучшей частоте. ensure_alive
            # переоткроет тот же вход при удержании Q/E.
            flat = sorted((p, index, rate) for index, peaks in profile.items()
                          for rate, p in peaks)
            if not flat:
                self.error = "нет доступных входных устройств"
                log("Микрофон недоступен: %s" % self.error)
                return False
            peak, chosen, working_rate = max(flat)
            log("Голоса в пробе не было: беру [%d] на %d Гц (пик %.4f)"
                % (chosen, working_rate, peak))

        best = (chosen, peak)
        best_rates = [working_rate]

        try:
            self._open(chosen)
            self._best_input = chosen
        except Exception as exc:  # noqa: BLE001
            self.error = str(exc)
            log("Микрофон [%d] не открылся: %s" % (chosen, exc))
            return False

        self._probe_peak = best[1] if best else 0.0
        self._silent_blocks = 0

        # Если родная частота молчит, а рабочие - другие (например, WASAPI
        # ME6S отдаёт голос на 48000, но не на 16000): открываем на частоте,
        # которая показала живой сигнал.
        if best_rates and self.device_rate not in best_rates:
            working = best_rates[0]
            log("Частота %d Гц молчит - переоткрываю [%d] на %d Гц"
                % (self.device_rate, self.device, working))
            try:
                self.stop()
                self._open(self.device, rate=working)
            except Exception as exc:  # noqa: BLE001
                log("Переоткрытие на %d Гц не удалось: %s" % (working, exc))

        if self._probe_peak < SILENCE_PEAK:
            # Вход в тишине открыт, но на кабину в этот момент никто не
            # говорил: пробуем оставить его, а при удержании тангенты
            # ensure_alive переоткроет тот же вход, если поток даст нули.
            log("Вход [%d] открыт без сигнала (возможно, тишина в кабине)"
                % self.device)

        # Вход зафиксирован: по «нулям» при открытии НЕ переключаемся - это
        # и теряло рабочий канал. Срыв в нули ловится в ensure_alive.
        log("Микрофон зафиксирован: [%d] %s, %d Гц -> %d Гц (пик %.4f)"
            % (self.device, self.device_name, self.device_rate,
               SAMPLES_PER_SEC, self._probe_peak))
        log("AUDIO INPUT SELECTED: backend=sounddevice device=%s name=%s rate=%d channels=mono"
            % (self.device, self.device_name, self.device_rate))
        return True

    def ensure_alive(self):
        """Защита от срыва в нули во время удержания V: если поток заметное
        время молчит, он переоткрывается на ТОМ ЖЕ зафиксированном входе.
        Возвращает True, если вход был переоткрыт."""
        if not self.capture or self.device is None:
            return False

        if self.level >= SILENCE_PEAK:
            self._silent_blocks = 0
            return False

        self._silent_blocks += 1

        # Если в записи уже есть звук, тишина в конце - это пауза, не срыв.
        if self.buffer:
            import numpy as np  # noqa: WPS433
            if float(np.abs(np.concatenate(self.buffer[-8:])).max()) >= SILENCE_PEAK:
                return False

        if self._silent_blocks < 30 or self._reopen_tried:
            return False

        log("Поток [%d] %s отдаёт нули - переоткрываю тот же вход"
            % (self.device, self.device_name))
        self._reopen_tried = True
        try:
            self.stop()
            # Переоткрываем на рабочей частоте: из проб start() известны
            # частоты с живым сигналом, родная может молчать.
            working = None
            for rate in input_rates(self.device):
                if test_input(self.device, rate=rate) >= SILENCE_PEAK:
                    working = rate
                    break
            self._open(self.device, rate=working or self.device_rate)
            self._silent_blocks = 0
            log("Вход [%d] переоткрыт на %d Гц, запись продолжается"
                % (self.device, self.device_rate))
            return True
        except Exception as exc:  # noqa: BLE001
            log("Переоткрытие [%d] не удалось: %s" % (self.device, exc))
            return False

    def begin(self):
        self.buffer = []
        self.capture = True
        self._silent_blocks = 0
        self._reopen_tried = False

    def end(self):
        """Добавляет хвост после отпускания тангенты и возвращает сигнал."""
        # Клавиша отпускается раньше последнего слога; оставляем поток
        # активным ещё 400 мс, чтобы не обрезать окончание фразы.
        self.capture = True
        time.sleep(PTT_TAIL_SEC)
        self.capture = False
        if not self.buffer:
            return None
        try:
            import numpy as np  # noqa: WPS433
            audio = np.concatenate(self.buffer)
        except Exception:  # noqa: BLE001
            audio = None
        self.buffer = []
        return audio

    def stop(self):
        try:
            if self.stream is not None:
                self.stream.stop()
                self.stream.close()
        except Exception:  # noqa: BLE001
            pass
        self.stream = None


# ---------------------------------------------------------------------------
# Основной цикл сервиса
# ---------------------------------------------------------------------------

class RadioService:
    def __init__(self):
        self.recognizer = Recognizer()
        self.speaker = Speaker()
        self.recorder = Recorder()
        self.reply_id = 0
        self.status = "IDLE"
        self.recognized = ""
        self.dsp_text = ""
        self.dsp_cleared = False
        self.error = False
        self.error_text = ""
        self.last_release_seq = 0
        self.ptt_was_pressed = False
        self.seq_initialized = False
        self.ready = False
        self.channel = 1
        self.mouse_ptt = False
        self.last_demo_announcement = ""
        self.radio_role = "instructor"
        self.regulation_ok = False
        self.channel_name = "ИНСТРУКТОР"
        self.demo_announcement_id = ""
        self.demo_announcement = ""
        self.demo_announcement_ts = 0.0
        self.service_ready = False
        self.demo_announcement_ack = ""
        self.last_request_seq = -1
        self.request_session = ""
        self.dialog_history = {"instructor": [], "dsp": []}
        # Автоматические реплики по ходу рейса (защёлки: строго 1 раз за рейс)
        self._auto_flags = set()
        self._auto_prev_overspeed = None
        self._auto_prev_epk = None
        self._auto_last_error_ts = 0.0
        self._auto_last_distance_km = 0.0
        # В очереди допустима только одна автореплика: остальные ждут
        # освобождения TTS (без накопления «пачек» при быстром проезде точек).
        self._auto_pending_count = 0
        self._auto_meta_cache = None
        self._auto_meta_ts = 0.0

    # --- публикация статуса ---
    def publish(self):
        status_text = {"RECORDING": "ЭФИР: ПЕРЕДАЧА", "PROCESSING": "ЭФИР: ОБРАБОТКА", "SPEAKING": "ГОВОРИТ ДСП" if self.radio_role == "dsp" else "ГОВОРИТ ИНСТРУКТОР"}.get(self.status, "ЭФИР: ПРИЁМ")
        write_json(RESPONSE_FILE, {
            "service_ready": self.service_ready,
            "status_text": status_text,
            "display_text": self.dsp_text,
            "dsp_cleared": self.dsp_cleared,
            "role": self.radio_role,
            "model": os.environ.get("MAGISTRAL_LLM_MODEL", "auto"),
            # Поля для HUD/телеметрии tu10-head (radio_response.json):
            "dsp_text": self.dsp_text,
            "recognized": self.recognized,
            "reply_id": self.reply_id,
            "error": self.error,
            "error_text": self.error_text,
            "level": float(getattr(self.recorder, "level", 0.0) or 0.0),
        })

    def reply(self, text, cleared, category, recognized, wav_name=""):
        self.dsp_text = text
        self.dsp_cleared = cleared
        self.recognized = recognized
        self.error = False
        self.error_text = ""
        self.status = "SPEAKING"
        self.reply_id += 1
        self.regulation_ok = self.radio_role == "dsp" and bool(cleared)
        log("ОЗВУЧКА: role=%s category=%s status=SPEAKING text=%s" % (self.radio_role, category, ascii(text)))
        self.publish()
        wav = SCRIPT_DIR.parent / "data" / "sounds" / wav_name if wav_name else None
        spoken = False
        if wav and wav.is_file():
            log("ОЗВУЧКА: role=%s engine=WAV file=%s" % (self.radio_role, wav.name))
            spoken = self.speaker.say_wav(wav)
        if not spoken:
            log("ОЗВУЧКА: role=%s engine=Silero/SAPI/PowerShell" % self.radio_role)
            spoken = self.speaker.say(text, self.radio_role)
        log("ОЗВУЧКА: role=%s status=%s" % (self.radio_role, "OK" if spoken else "ERROR"))
        time.sleep(0.2)
        self.status = "IDLE"
        self.publish()

    # --- очередь TTS/обработки: ответы и автоматические реплики ------------
    def _ensure_job_queue(self):
        jobs = getattr(self, "_release_jobs", None)
        if jobs is None:
            jobs = queue.Queue()
            self._release_jobs = jobs

            def worker():
                while True:
                    job = jobs.get()
                    try:
                        if isinstance(job, dict) and job.get("kind") == "auto":
                            self._speak_auto(job.get("role", "instructor"),
                                             job.get("text", ""),
                                             job.get("category", "auto"))
                        else:
                            self._handle_release_sync(job)
                    except Exception as exc:  # noqa: BLE001
                        log("Ошибка обработки передачи: %s" % exc)
                    finally:
                        if isinstance(job, dict) and job.get("kind") == "auto":
                            self._auto_pending_count = max(0, self._auto_pending_count - 1)

            threading.Thread(target=worker, name="release-worker", daemon=True).start()
        return jobs

    def _speak_auto(self, role, text, category):
        """Голосовая реплика по ходу рейса; dsp_cleared не изменяется."""
        if not text:
            return
        self.radio_role = "dsp" if role == "dsp" else "instructor"
        self.channel = 2 if self.radio_role == "dsp" else 1
        self.channel_name = "ДСП (ЭФИР)" if self.radio_role == "dsp" else "ИНСТРУКТОР"
        self.dsp_text = text
        self.recognized = ""
        self.error = False
        self.error_text = ""
        self.reply_id += 1
        self.status = "SPEAKING"
        log("ОЗВУЧКА АВТО: role=%s category=%s text=%s" % (self.radio_role, category, ascii(text)))
        self.publish()
        spoken = self.speaker.say(text, self.radio_role)
        log("ОЗВУЧКА АВТО: role=%s status=%s" % (self.radio_role, "OK" if spoken else "ERROR"))
        time.sleep(0.2)
        self.status = "IDLE"
        self.publish()

    def _enqueue_auto(self, role, text, category):
        """Автореплика ставится в TTS только без тангенты и только по одной.

        Если предыдущая автореплика ещё звучит/ждёт в очереди, новая не
        накапливается: событие останется непрочитанным и повторится позже,
        когда TTS освободится (защёлка ставится только при успехе).
        """
        if (self.ptt_was_pressed or self.status in ("RECORDING", "PROCESSING", "SPEAKING")
                or getattr(self, "_auto_pending_count", 0) > 0):
            return False
        self._auto_pending_count = getattr(self, "_auto_pending_count", 0) + 1
        try:
            self._ensure_job_queue().put({"kind": "auto", "role": role,
                                          "text": _speech_clean(text),
                                          "category": category})
        except Exception:
            self._auto_pending_count = max(0, self._auto_pending_count - 1)
            raise
        return True

    def _meta_cached(self):
        """Параметры рейса с кэшем на 1 с, чтобы не читать файл каждый кадр."""
        now = time.time()
        if self._auto_meta_cache is None or (now - self._auto_meta_ts) >= 1.0:
            self._auto_meta_cache = _trip_meta()
            self._auto_meta_ts = now
        return self._auto_meta_cache

    def step_auto_events(self, state, pressed):
        """Живые реплики по реальным фазам рейса и скорости.

        Фазы берутся из trip_session.json: отправление -> перегон -> подход
        (за approach_distance_m до станции прибытия) -> прибытие. Очередь TTS
        держит не более одной автореплики, поэтому при быстром проезде точек
        реплики не накапливаются пачкой.
        """
        if pressed or self.ptt_was_pressed or self.status in ("RECORDING", "PROCESSING"):
            return
        train = state.get("train", {}) if isinstance(state, dict) else {}
        if not isinstance(train, dict):
            return
        try:
            distance_km = float(train.get("distance_km", 0.0) or 0.0)
            speed_kmh = float(train.get("speed_kmh", 0.0) or 0.0)
            overspeed = int(train.get("overspeed_count", 0) or 0)
            approach_overspeed = int(train.get("approach_overspeed_count", 0) or 0)
            epk = int(train.get("epk_trips_count", 0) or 0)
        except (TypeError, ValueError):
            return
        dsp_cleared = bool(train.get("dsp_cleared", False))
        trip_completed = bool(train.get("trip_completed", False))

        meta = self._meta_cached()
        train_no = meta["train_number"] or "без номера"
        dep = meta["departure_station"]
        arrival = meta["arrival_station"] or "станция назначения"
        target_km = max(0.05, meta["target_distance_m"] / 1000.0)
        approach_km = max(0.0, target_km - meta["approach_distance_m"] / 1000.0)
        line_km = min(4.4, target_km * 0.30) if target_km > 5.0 else max(1.0, target_km * 0.40)
        limit_kmh = int(round(meta["approach_speed_kmh"]))

        # Новый рейс (дистанция сброшена) - защёлки сбрасываются
        if distance_km < 0.05 and self._auto_last_distance_km > 0.5:
            self._auto_flags.clear()
            self._auto_prev_overspeed = None
            self._auto_prev_epk = None
            self._auto_prev_approach_overspeed = None
            self._auto_last_error_ts = 0.0
        self._auto_last_distance_km = distance_km

        if self._auto_prev_overspeed is None:
            self._auto_prev_overspeed = overspeed
            self._auto_prev_epk = epk
        if getattr(self, "_auto_prev_approach_overspeed", None) is None:
            self._auto_prev_approach_overspeed = approach_overspeed

        # Реакция на ошибки в пути (кулдаун 45 с). Приоритет у подхода 20 км/ч.
        now = time.time()
        error_text, error_cat = None, None
        if epk > self._auto_prev_epk:
            error_text = ("Допущен срыв ЭПК. Снизь скорость, восстанови тормозную "
                          "магистраль и подтверди бдительность клавишей C.")
            error_cat = "auto_epk"
        elif approach_overspeed > self._auto_prev_approach_overspeed:
            error_text = ("Внимание, превышение ограничения %d километров в час на "
                          "участке подхода к станции %s! Немедленно снизь скорость "
                          "служебным торможением." % (limit_kmh, arrival))
            error_cat = "auto_approach_overspeed"
        elif overspeed > self._auto_prev_overspeed:
            error_text = ("Внимание, превышение установленной скорости! "
                          "Примени служебное торможение и снизь скорость.")
            error_cat = "auto_overspeed"
        self._auto_prev_overspeed = overspeed
        self._auto_prev_epk = epk
        self._auto_prev_approach_overspeed = approach_overspeed
        if error_text and (now - self._auto_last_error_ts) >= 45.0:
            if self._enqueue_auto("instructor", error_text, error_cat):
                self._auto_last_error_ts = now

        # 1. Плавное отправление (инструктор): после разрешения ДСП, не на
        # стоянке и с реальной скоростью хотя бы 3 км/ч.
        if ("departure" not in self._auto_flags and dsp_cleared
                and distance_km >= 0.15 and speed_kmh >= 3.0):
            text = ("Хорошо тронулся, уверенно и плавно. Контролируй показания "
                    "КЛУБ-У и соблюдай установленную скорость.")
            if self._enqueue_auto("instructor", text, "auto_departure"):
                self._auto_flags.add("departure")

        # 2. Выход на перегон после станции отправления (ДСП).
        if "peregon" not in self._auto_flags and dsp_cleared and distance_km >= line_km:
            text = ("Дежурный по станции %s. Поезд номер %s проследовал станцию "
                    "и вышел на перегон к станции %s. Соблюдайте установленную "
                    "скорость и следите за показаниями локомотивного светофора."
                    % (dep, train_no, arrival))
            if self._enqueue_auto("dsp", text, "auto_route"):
                self._auto_flags.add("peregon")

        # 3. Вход в реальный участок подхода к станции прибытия (ДСП, затем инструктор).
        in_approach = dsp_cleared and distance_km >= approach_km
        if "approach_dsp" not in self._auto_flags and in_approach:
            text = ("Дежурный по станции %s. Поезд номер %s приближается к станции %s. "
                    "На участке подхода действует ограничение скорости %d километров "
                    "в час, снизьте скорость заранее." % (dep, train_no, arrival, limit_kmh))
            if self._enqueue_auto("dsp", text, "auto_approach_dsp"):
                self._auto_flags.add("approach_dsp")
        if "approach_instructor" not in self._auto_flags and in_approach:
            text = ("Приближаемся к станции %s. Включено ограничение %d километров в час: "
                    "заранее подготовь тормоза, кран 395 во второе положение для зарядки "
                    "магистрали, остановку выполняй краном 254 плавно, без резких ступеней."
                    % (arrival, limit_kmh))
            if self._enqueue_auto("instructor", text, "auto_approach_instructor"):
                self._auto_flags.add("approach_instructor")

        # 4. Прибытие и завершение рейса (ДСП, затем инструктор).
        if trip_completed and "arrival_dsp" not in self._auto_flags:
            text = ("Дежурный по станции %s. Поздравляю с прибытием поезда номер %s "
                    "на станцию %s. Остановка выполнена, маршрут пройден."
                    % (dep, train_no, arrival))
            if self._enqueue_auto("dsp", text, "auto_arrival_dsp"):
                self._auto_flags.add("arrival_dsp")
        if trip_completed and "arrival_instructor" not in self._auto_flags:
            text = ("Рейс завершён. Ты прошёл маршрут до станции %s и плавно "
                    "остановился на станции назначения. Смена завершена - выйди "
                    "из симулятора, чтобы посмотреть протокол разбора." % arrival)
            if self._enqueue_auto("instructor", text, "auto_arrival_instructor"):
                self._auto_flags.add("arrival_instructor")

    # --- обработка одной передачи машиниста ---
    def handle_release(self, state):
        """Ставит передачу в очередь: STT/LLM/TTS не блокируют приём тангенты."""
        jobs = self._ensure_job_queue()
        self.status = "PROCESSING"
        self.publish()
        jobs.put(state)

    def _handle_release_sync(self, state):
        train = state.get("train", {}) if isinstance(state, dict) else {}
        ptt = state.get("ptt", {}) if isinstance(state, dict) else {}
        self.radio_role = "dsp" if self.channel == 2 else "instructor"
        station = _trip_meta(train)["departure_station"]

        self.status = "PROCESSING"
        self.recognized = ""
        self.error = False
        self.error_text = ""
        self.publish()

        audio = self.recorder.end()

        # Длительность и громкость записи - в журнал: по нему видно, слышал
        # ли микрофон фразу, и почему ДСП просит повторить.
        if audio is None:
            duration, peak, rms = 0.0, 0.0, 0.0
            log("Тангента отпущена: запись пуста (микрофон не выдал данных)")
        else:
            duration, peak, rms = describe_audio(audio)
            log("Тангента отпущена: %.2f с, пик %.3f, rms %.4f"
                % (duration, peak, rms))
        log("PIPELINE capture: role=%s duration=%.3fs peak=%.4f rms=%.5f samples=%d"
            % (self.radio_role, duration, peak, rms, 0 if audio is None else len(audio)))

        repeat_text = (
            "Дежурный по станции %s. Вас не понял, повторите вызов по регламенту: "
            "диспетчер, станция %s, тепловоз, прошу разрешение на следование."
            % (station, station))

        # 1) Слишком короткая запись или тишина: микрофон не услышал фразу
        if audio is None or duration < MIN_SPEECH_SEC or peak < SILENCE_PEAK:
            if audio is None:
                reason = "нет данных микрофона"
            elif duration < MIN_SPEECH_SEC:
                reason = "очень короткая передача (%.2f с)" % duration
            else:
                reason = "тишина в микрофоне (пик %.3f)" % peak
            log("Не распознано: %s" % reason)
            self.reply(repeat_text, False, "repeat", "")
            return

        # 2) Модель ещё загружается: всё равно отвечаем голосом, но честно
        if not self.ready:
            self.reply(
                "Машинист, дежурный по станции %s на связи. Система распознавания "
                "ещё загружается, подождите несколько секунд и повторите вызов." % station,
                False, "not_ready", "")
            return

        # 3) Распознавание (нормализация громкости: рация в кабине тихая)
        peak_audio = float(abs(audio).max()) if len(audio) else 0.0
        if peak_audio > 1e-4:
            # Мягкая нормализация только аудио: текст распознавания не
            # подменяется и не исправляется принудительно.
            import numpy as np  # noqa: WPS433
            target_peak = 0.82
            gain = min(8.0, target_peak / peak_audio) if peak_audio < target_peak else 1.0
            normalized = audio * gain
            audio = np.tanh(normalized * 1.05) / np.tanh(1.05)

        recognized = self.recognizer.recognize(audio)
        log("Машинист расслышан: %s" % ascii(recognized))
        log("PIPELINE faster-whisper: role=%s transcript=%s" % (self.radio_role, ascii(recognized)))
        self.recognized = recognized

        history = self.dialog_history[self.radio_role]
        text, cleared, category = llm_or_rules(self.radio_role, recognized, train, history)
        # Сохраняем только последние 8 сообщений на каждую роль (4 пары).
        if recognized:
            history.extend(({"role": "user", "content": recognized},
                            {"role": "assistant", "content": text}))
            del history[:-LLM_HISTORY_LIMIT]

        # 4) Даже «раз раз»/шум: голосом просим повторить по регламенту
        if category == "repeat" and len((recognized or "").strip()) < 3:
            text = repeat_text

        self.reply(text, cleared, category, recognized)

    def handle_text(self, text, state):
        """Резервный текстовый канал проходит тот же LLM/правила/TTS этап."""
        train = state.get("train", {}) if isinstance(state, dict) else {}
        recognized = str(text or "").strip()
        self.status = "PROCESSING"
        self.publish()
        log("TEXT INPUT: role=%s text=%s" % (self.radio_role, ascii(recognized)))
        history = self.dialog_history[self.radio_role]
        answer, cleared, category = llm_or_rules(self.radio_role, recognized, train, history)
        if recognized:
            history.extend(({"role": "user", "content": recognized},
                            {"role": "assistant", "content": answer}))
            del history[:-LLM_HISTORY_LIMIT]
        self.reply(answer, cleared, category, recognized)

    def process_single_probe(self):
        self.radio_role = "dsp"
        self.channel = 2
        meta = _trip_meta()
        num = meta["train_number"]
        dep = meta["departure_station"]
        self.handle_text("Диспетчер, станция %s, поезд %s, локомотив готов, прошу разрешение на следование"
                         % (dep, num or "номер"),
                         {"train": {"diesel_running": True, "diesel_rpm": 800,
                                    "brakes_charged": True, "klub_setup": True,
                                    "checklist_done": True, "station": dep,
                                    "train_number": num,
                                    "departure_station": dep,
                                    "arrival_station": meta["arrival_station"]}})

    # --- один шаг цикла ---
    def step(self):
        state = read_json(STATE_FILE)
        cmd = read_json(REQUEST_FILE)
        ptt_data = state.get("ptt", {}) if isinstance(state, dict) else {}
        releases = state.get("releases", {}) if isinstance(state, dict) else {}
        # Основной IPC создаёт tu10-head: radio_state.json содержит состояние
        # Q/E PTT напрямую. radio_request.json сохраняем для текстового ввода
        # и совместимости со старыми оболочками.
        state_source = isinstance(state, dict) and "ptt" in state
        if not state_source and not isinstance(cmd, dict):
            return
        text_event = isinstance(cmd, dict) and str(cmd.get("event", "")) == "text"
        if state_source and not text_event:
            cmd = {
                **(cmd if isinstance(cmd, dict) else {}),
                "seq": releases.get("ptt_release_seq", 0),
                "session_id": "tu10-head-state",
                "channel": ptt_data.get("channel", 1),
                "ptt_pressed": ptt_data.get("pressed", False),
                "release_seq": releases.get("ptt_release_seq", 0),
            }
        try:
            seq = int(cmd.get("seq", -1))
        except (TypeError, ValueError):
            return
        session = str(cmd.get("session_id", ""))
        if session != self.request_session:
            self.request_session = session
            self.last_request_seq = -1
            self.seq_initialized = False
        if (not state_source or text_event) and seq <= self.last_request_seq:
            return
        if not state_source or text_event:
            self.last_request_seq = seq
        ptt_data = state.get("ptt", {}) if isinstance(state, dict) else {}
        channel_value = cmd.get("channel", ptt_data.get("channel", 1))
        self.channel = 2 if int(channel_value or 1) == 2 else 1
        self.radio_role = "dsp" if self.channel == 2 else "instructor"
        self.channel_name = "ДСП (ЭФИР)" if self.radio_role == "dsp" else "ИНСТРУКТОР"
        event = str(cmd.get("event", "none"))
        pressed = bool(cmd.get("ptt_pressed", ptt_data.get("pressed", False)))
        if event == "intro_briefing":
            self.radio_role = "instructor"
            meta = _trip_meta()
            dep = meta["departure_station"]
            arrival = meta["arrival_station"] or "станция назначения"
            num = meta["train_number"] or "номер"
            self.reply("Машинист, приветствую в кабине ТУ10М. Твоё задание: произвести запуск локомотива — порядок действий в планшете по клавише Tab — и проследовать со станции %s до станции %s с остановкой. Для ввода в КЛУБ-У используй табельный номер 1408 и номер поезда %s. Приступай к запуску" % (dep, arrival, num), False, "intro_briefing", "", "instructor_intro.wav")
            return
        if event == "launch_completed":
            self.radio_role = "instructor"
            self.reply("Тепловоз запущен. Теперь выйди на связь с дежурным по станции: удерживай клавишу E и доложи о готовности к отправлению по регламенту из планшета. Клавиша Q — связь с инструктором", False, "launch_completed", "", "instructor_ready.wav")
            return
        if state is None:
            state = {}

        if state_source and not text_event:
            if pressed:
                self.radio_role = "dsp" if self.channel == 2 else "instructor"
                self.channel_name = "ДСП (ЭФИР)" if self.channel == 2 else "ИНСТРУКТОР"
            if pressed != self.ptt_was_pressed:
                log("IPC radio_state: file=%s ptt=%s channel=%s release_seq=%s" %
                    (STATE_FILE, pressed, self.radio_role, releases.get("ptt_release_seq", 0)))
            if pressed and not self.ptt_was_pressed:
                log("PTT: role=%s channel=%s status=START" % (self.radio_role, self.channel_name))
                if self.ready:
                    self.recorder.begin()
                self.status = "RECORDING"
                self.dsp_text = ""
                self.ptt_was_pressed = True
                self.last_release_seq = seq
                self.publish()
            elif not pressed and self.ptt_was_pressed:
                log("PTT: role=%s channel=%s status=RELEASE" % (self.radio_role, self.channel_name))
                self.handle_release(state)
                self.ptt_was_pressed = False
                self.last_release_seq = seq
            if pressed:
                self.recorder.ensure_alive()
            self.step_auto_events(state, pressed)
            return

        if text_event:
            self.radio_role = "dsp" if self.channel == 2 else "instructor"
            self.handle_text(str(cmd.get("text", "")), state if isinstance(state, dict) else {})
            return

        if not self.seq_initialized:
            # Первый кадр после запуска: старые передачи не воспроизводим, но
            # если V уже удерживается - начинаем запись сразу (иначе первая
            # передача после старта сервиса пропадала).
            self.last_release_seq = seq
            self.seq_initialized = True
            if pressed:
                log("PTT: role=%s channel=%s status=START" % (self.radio_role, self.channel_name))
                if self.ready:
                    self.recorder.begin()
                self.status = "RECORDING"
                self.ptt_was_pressed = True
                self.publish()
                return

        if pressed and not self.ptt_was_pressed:
            # Фронт нажатия тангенты - начало передачи
            log("PTT: role=%s channel=%s status=START" % (self.radio_role, self.channel_name))
            if self.ready:
                self.recorder.begin()
            self.status = "RECORDING"
            self.dsp_text = ""
            self.publish()
        elif not pressed and self.ptt_was_pressed:
            # Отпускание: распознаём ровно эту передачу
            log("PTT: role=%s channel=%s status=RELEASE" % (self.radio_role, self.channel_name))
            self.handle_release(state)

        # Удержание V: следим, чтобы поток микрофона не ушёл в нули
        if pressed:
            self.recorder.ensure_alive()

        self.ptt_was_pressed = pressed
        self.last_release_seq = seq

        # Уровень микрофона для HUD (каждый шаг цикла, 20 раз в секунду)
        if self.status in ("IDLE", "RECORDING"):
            self.publish()

    def start_async_loader(self):
        def loader():
            if not ensure_dependencies(auto_install=True):
                self.error = True
                self.error_text = "не установлены пакеты распознавания речи"
                log("Зависимости не установлены")
                return
            self.recognizer.load()
            self.ready = self.recognizer.model is not None
            if not self.ready:
                self.error = True
                self.error_text = self.recognizer.load_error or "модель не загружена"

        def voice_loader():
            # Голос ДСП грузится отдельным потоком: голос (Silero) и слух
            # (faster-whisper) не ждут друг друга.
            self.speaker.load()

        threading.Thread(target=loader, name="model-loader", daemon=True).start()

    def run(self):
        log("Сервис ДСП запущен (pid %s), каталог %s" % (os.getpid(), SCRIPT_DIR))
        try:
            PID_FILE.write_text(str(os.getpid()), encoding="utf-8")
        except OSError:
            pass

        # Шапка журнала: какое устройство записи выбрано Windows по умолчанию
        try:
            import sounddevice as sd  # noqa: WPS433
            dev = sd.query_devices(kind="input")
            log("Микрофон по умолчанию: [%s] %s" % (dev.get("index", "?"), dev.get("name", "?")))
        except Exception as exc:  # noqa: BLE001
            log("Микрофон по умолчанию не определён: %s" % exc)

        self.publish()
        # Голос ДСП (Silero) - первым: первая же передача должна получить
        # живой ответ. Параллельно с микрофоном и распознавателем.
        voice_thread = threading.Thread(target=self.speaker.load, name="voice-loader", daemon=True)
        voice_thread.start()

        if not self.recorder.start():
            # Без микрофона ДСП всё равно отвечает голосом (просит повторить),
            # но в журнал и карточку попадает причина - что именно не так.
            self.error = True
            self.error_text = "микрофон недоступен: %s" % (self.recorder.error or "нет устройства")
            log("ВНИМАНИЕ: %s" % self.error_text)
            self.publish()
        self.start_async_loader()
        self.service_ready = True
        log("СЕРВИС: service_ready=true, PTT и команды брифинга принимаются")
        log("SERVICE READY: state_file=%s request_file=%s mic=%s" %
            (STATE_FILE, REQUEST_FILE, self.recorder.device_name or "unavailable"))
        self.publish()

        while True:
            if KILL_FILE.exists():
                log("Получен запрос завершения (radio_service_kill)")
                break
            try:
                self.step()
            except Exception as exc:  # noqa: BLE001
                log("Ошибка цикла: %s\n%s" % (exc, traceback.format_exc()))
            time.sleep(0.05)

        self.recorder.stop()
        cleanup_files()
        try:
            KILL_FILE.unlink()
        except OSError:
            pass
        log("Сервис ДСП остановлен")


# ---------------------------------------------------------------------------
# Точка входа
# ---------------------------------------------------------------------------

def main(argv):
    global _console

    _console = "--console" in argv
    initialize_diagnostic_log()

    if "--text" in argv:
        index = argv.index("--text")
        text_args = argv[index + 1:] if index + 1 < len(argv) else []
        if "--channel" in text_args:
            text_args = text_args[:text_args.index("--channel")]
        phrase = " ".join(text_args)
        role = "dsp"
        if "--channel" in argv:
            ci = argv.index("--channel")
            if ci + 1 < len(argv) and argv[ci + 1].lower() in ("instructor", "dsp"):
                role = argv[ci + 1].lower()
        if "--no-tts" in argv:
            role += "_no_tts"
        actual_role = role.replace("_no_tts", "")
        train = {"diesel_running": True, "diesel_rpm": 800,
                 "brakes_charged": True, "klub_setup": True,
                 "checklist_done": True, "station": "Волгодонская"}
        history = []
        text, cleared, category = llm_or_rules(actual_role, phrase, train, history)
        print("Канал: %s | категория: %s | dsp_cleared=%s" % (actual_role, category, cleared))
        print(text)
        if "_no_tts" not in role:
            Speaker().say(text, actual_role)
        return 0

    if "--probe" in argv:
        service = RadioService()
        service.service_ready = True
        service.ready = True
        service.recorder.device_name = "probe (без микрофона)"
        service.process_single_probe()
        return 0

    if "--selftest" in argv:
        # Проверка регламента на наборе фраз (без микрофона и озвучки)
        ready = {"diesel_running": True, "diesel_rpm": 800, "brakes_charged": True,
                 "klub_setup": True, "checklist_done": True, "station": "Волгодонская"}
        cold = {"diesel_running": False, "diesel_rpm": 0, "brakes_charged": False,
                "klub_setup": False, "checklist_done": False, "station": "Волгодонская"}
        cases = [
            ("Диспетчер, станция Волгодонская, тепловоз просит разрешение на следование", ready),
            ("Разрешите отправление пожалуйста", ready),
            ("Диспетчер, станция Волгодонская, тепловоз просит разрешение на следование", cold),
            ("", ready),
        ]
        ok = True
        for phrase, train in cases:
            text, cleared, category = build_reply(phrase, train)
            print("[%s] cleared=%s | %s" % (category, cleared, text))
            ok = ok and bool(text)
        print("SELFTEST:", "OK" if ok else "FAIL")
        return 0 if ok else 1

    if "--setup" in argv:
        ensure_dependencies(auto_install=True)
        recognizer = Recognizer()
        recognizer.load()
        return 0 if recognizer.model is not None else 1

    # Надзиратель мог запустить интерпретатор без пакетов (заглушка Windows):
    # уходим на найденный рабочий Python, чтобы рация не оставалась немой.
    if _reexec_with_dependencies():
        return 0

    # Второй экземпляр не нужен: он занял бы тот же микрофон и выход TTS.
    other_pid = another_instance_pid()
    if other_pid:
        log("Сервис ДСП уже запущен (pid %s) - второй экземпляр не требуется" % other_pid)
        return 0
    try:
        PID_FILE.write_text(str(os.getpid()), encoding="utf-8")
    except OSError:
        pass

    if not ensure_dependencies(auto_install=True):
        log("Сервис не может работать без пакетов распознавания речи")
        write_json(RESPONSE_FILE, {
            "service_ready": False,
            "status_text": "ЭФИР: ПРИЁМ",
            "display_text": "Сервис распознавания речи недоступен",
            "dsp_cleared": False,
        })
        return 1

    service = RadioService()
    try:
        service.run()
    except KeyboardInterrupt:
        service.recorder.stop()
        cleanup_files()
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
