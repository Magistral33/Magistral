#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Сборщик релиза проекта «МАГИСТРАЛЬ».

Пример запуска:
    python scripts\\build_release.py 1.0.1

Что делает скрипт:
  1. Обновляет current_version в deploy\\bin\\update_config.json.
  2. Очищает deploy от временных и персональных runtime-файлов,
     не трогая deploy\\python и deploy\\ai\\models.
  3. Собирает в F:\\Archive\\magistral_rrs:
       - Magistral-RRS-v<версия>.zip       (< 2 ГБ, без routes и data);
       - Magistral-RRS-v<версия>-FULL.zip  (полный автономный архив).
  4. Печатает SHA-256 обоих архивов и готовый текст для GitHub Releases.
"""

import argparse
import fnmatch
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parent.parent
DEPLOY_DIR = REPO_ROOT / "deploy"
OUT_DIR = REPO_ROOT.parent
UPDATE_CONFIG = DEPLOY_DIR / "bin" / "update_config.json"

CLEAN_PATTERNS = [
    "*.old*", "*.log*", "*.pid", "*.tmp",
    "radio_state.json", "radio_response.json",
    "last_trip.json", "last_report.json",
    "profile_history.json", "vk_link_state.json", "vk_token.txt",
]
SKIP_CLEAN_PARTS = ("python", "models")


def parse_args():
    parser = argparse.ArgumentParser(description="Сборка релиза МАГИСТРАЛЬ")
    parser.add_argument("version", help="Версия релиза, например 1.0.1 или v1.0.1")
    return parser.parse_args()


def normalize_version(raw):
    version = raw.strip()
    if version.lower().startswith("v"):
        version = version[1:]
    if not re.fullmatch(r"\d+\.\d+(\.\d+)?([-.][0-9A-Za-z.-]+)?", version):
        raise SystemExit("Некорректная версия: %r (ожидается, например, 1.0.1)" % raw)
    return version


def update_version(version):
    if not UPDATE_CONFIG.is_file():
        raise SystemExit("Не найден %s" % UPDATE_CONFIG)
    data = json.loads(UPDATE_CONFIG.read_text(encoding="utf-8"))
    data["current_version"] = version
    data.setdefault("branch", "main")
    UPDATE_CONFIG.write_text(json.dumps(data, ensure_ascii=False, indent=4) + "\n",
                             encoding="utf-8")
    print("[1/4] Версия в %s: %s" % (UPDATE_CONFIG, version))


def cleanup_deploy():
    removed = 0
    if not DEPLOY_DIR.is_dir():
        return removed
    for path in DEPLOY_DIR.rglob("*"):
        if not path.is_file():
            continue
        rel = path.relative_to(DEPLOY_DIR)
        if any(part in SKIP_CLEAN_PARTS for part in rel.parts[:-1]):
            continue
        if any(fnmatch.fnmatch(path.name, pat) for pat in CLEAN_PATTERNS):
            try:
                path.unlink()
                removed += 1
            except OSError as exc:
                print("  ! не удалось удалить %s: %s" % (path, exc), file=sys.stderr)
    print("[2/4] Очистка deploy: удалено файлов — %d" % removed)
    return removed


def sha256_file(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1024 * 1024), b""):
            h.update(chunk)
    return h.hexdigest()


def make_zip_tar(tar_exe, archive, full):
    args = [tar_exe, "-a", "-c", "-f", str(archive)]
    if not full:
        args += ["--exclude", "deploy/routes", "--exclude", "deploy/routes/*",
                 "--exclude", "deploy/data", "--exclude", "deploy/data/*"]
    args += ["-C", str(REPO_ROOT), "deploy"]
    print("  tar:", " ".join(args))
    subprocess.run(args, check=True)


def make_zip_python(archive, full):
    import zipfile
    with zipfile.ZipFile(archive, "w", compression=zipfile.ZIP_DEFLATED,
                         compresslevel=1, allowZip64=True) as zf:
        for path in sorted(DEPLOY_DIR.rglob("*")):
            if not path.is_file():
                continue
            rel = path.relative_to(DEPLOY_DIR)
            if not full and rel.parts and rel.parts[0] in ("routes", "data"):
                continue
            zf.write(path, arcname="deploy/" + rel.as_posix())


def build_zip(archive, full):
    if archive.exists():
        archive.unlink()
    tar_exe = shutil.which("tar")
    if tar_exe:
        make_zip_tar(tar_exe, archive, full)
    else:
        make_zip_python(archive, full)
    if not archive.is_file():
        raise SystemExit("Архив не создан: %s" % archive)
    return archive


def main():
    args = parse_args()
    version = normalize_version(args.version)
    print("=== СБОРКА РЕЛИЗА МАГИСТРАЛЬ v%s ===" % version)

    update_version(version)
    cleanup_deploy()

    compact = OUT_DIR / ("Magistral-RRS-v%s.zip" % version)
    full = OUT_DIR / ("Magistral-RRS-v%s-FULL.zip" % version)
    print("[3/4] Сборка архивов в %s" % OUT_DIR)
    print("  Компактный (GitHub Releases, без deploy/routes и deploy/data)...")
    build_zip(compact, full=False)
    print("  Полный (локальный перенос)...")
    build_zip(full, full=True)

    compact_size = compact.stat().st_size
    if compact_size >= 2 * 1024 * 1024 * 1024:
        raise SystemExit("ОШИБКА: компактный архив %.2f МБ >= 2 ГБ" % (compact_size / 1048576))

    compact_sha = sha256_file(compact)
    full_sha = sha256_file(full)
    print("[4/4] Готово.\n")
    print("КОМПАКТНЫЙ АРХИВ (для GitHub Releases, автообновление):")
    print("  Файл:   %s" % compact)
    print("  Размер: %d байт (%.2f МБ / %.3f ГБ)" % (compact_size, compact_size / 1048576, compact_size / 1073741824))
    print("  SHA-256: %s" % compact_sha)
    print()
    print("ПОЛНЫЙ АРХИВ (для первичной установки / локального переноса):")
    print("  Файл:   %s" % full)
    print("  Размер: %d байт (%.2f МБ / %.3f ГБ)" % (full.stat().st_size, full.stat().st_size / 1048576, full.stat().st_size / 1073741824))
    print("  SHA-256: %s" % full_sha)
    print()
    print("=" * 72)
    print("ТЕКСТ ДЛЯ ПУБЛИКАЦИИ РЕЛИЗА НА GITHUB")
    print("=" * 72)
    print("Тег релиза: v%s" % version)
    print("Ветка-цель: main")
    print("Название: МАГИСТРАЛЬ v%s — тренажёр ТУ10М-001" % version)
    print()
    print("Описание:")
    print("Релиз МАГИСТРАЛЬ v%s." % version)
    print()
    print("• Компактный архив для автообновления (GitHub Releases):")
    print("  Magistral-RRS-v%s.zip" % version)
    print("  Размер: %d байт (%.2f МБ)" % (compact_size, compact_size / 1048576))
    print("  SHA-256: %s" % compact_sha)
    print()
    print("• Полный автономный архив для первичной установки (при необходимости):")
    print("  Magistral-RRS-v%s-FULL.zip" % version)
    print("  Размер: %d байт (%.2f МБ)" % (full.stat().st_size, full.stat().st_size / 1048576))
    print("  SHA-256: %s" % full_sha)
    print()
    print("Команда загрузки (GitHub CLI):")
    print("  gh release create v%s \"%s\" --title \"МАГИСТРАЛЬ v%s\" --notes \"Релиз МАГИСТРАЛЬ v%s\"" % (version, compact, version, version))
    print("Важно: прикрепляйте компактный .zip как единственный .zip-ассет релиза;")
    print("GitHub должен заполнить digest = sha256:%s." % compact_sha)
    print("=" * 72)


if __name__ == "__main__":
    try:
        main()
    except subprocess.CalledProcessError as exc:
        raise SystemExit("Ошибка выполнения команды: %s" % exc)
