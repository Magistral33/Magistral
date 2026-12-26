#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Инспекция и настройка PBR-материалов кабины тепловоза ТУ10М-001.

Скрипт читает deploy/data/models/tu10/tu10.gltf в памяти, выводит компактную
сводку материалов пульта, кабины, стёкол и приборов, после чего корректирует
metallicFactor и roughnessFactor. Перед сохранением создаётся резервная копия
tu10.gltf.bak.

Запуск:
    deploy\\python\\python.exe scripts\\inspect_and_tune_tu10_materials.py
"""

import json
import shutil
import sys
from collections import defaultdict
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parent.parent
GLTF_PATH = REPO_ROOT / "deploy" / "data" / "models" / "tu10" / "tu10.gltf"

# Параметры PBR для групп материалов
PLASTIC = {"metallicFactor": 0.05, "roughnessFactor": 0.72}
PAINTED_METAL = {"metallicFactor": 0.35, "roughnessFactor": 0.45}
GLASS = {"roughnessFactor": 0.08}

# Точные имена материалов (с учётом нумерованных копий .001, .002 и т.п.)
PLASTIC_PREFIXES = (
    "Material__pult_ep1m",
    "Material__pedestal_ep1m",
    "Material #8.004",
    "Material #8.045",
    "Default",
    "Material_0",
    "Material #11.001",
    "Material #11.002",
    "Material__INTERIOR",
)

PAINTED_METAL_PREFIXES = (
    "metal2__KUZOV",
    "Material.006__KUZOV",
    "Material.006__dvorn",
    "Material__KUZOV",
    "Material.001__KUZOV",
    "Material.002__KUZOV",
    "Material.003__KUZOV",
    "red__KUZOV",
)

GLASS_PREFIXES = (
    "Material #9 cab1",
)

# Префиксы материалов, попадающие в сводку
SUMMARY_PREFIXES = PLASTIC_PREFIXES + PAINTED_METAL_PREFIXES + GLASS_PREFIXES + (
    "Gauge ",
    "Material CAB1_MSUD",
    "Needle ",
)


def match_prefix(name, prefixes):
    return any(name == p or name.startswith(p + ".") for p in prefixes)


def classify(name):
    if match_prefix(name, GLASS_PREFIXES):
        return "стекло"
    if match_prefix(name, PLASTIC_PREFIXES):
        return "пластик"
    if match_prefix(name, PAINTED_METAL_PREFIXES):
        return "металл"
    return None


def load_gltf(path):
    return json.loads(path.read_text(encoding="utf-8"))


def image_uri(gltf, texture_index):
    if texture_index is None:
        return "-"
    tex = gltf["textures"][texture_index]
    source = tex.get("source")
    if source is None:
        return "-"
    return gltf["images"][source].get("uri", "-")


def material_texture(gltf, material, slot):
    pbr = material.get("pbrMetallicRoughness", {})
    return image_uri(gltf, pbr.get(slot, {}).get("index"))


def nodes_by_material(gltf):
    use = defaultdict(list)
    for node in gltf.get("nodes", []):
        mesh_index = node.get("mesh")
        if mesh_index is None:
            continue
        for prim in gltf["meshes"][mesh_index].get("primitives", []):
            use[prim.get("material")].append(node.get("name", "?"))
    return use


def print_summary(gltf):
    use = nodes_by_material(gltf)
    print("Сводка материалов пульта/кабины/стёкол/приборов:")
    print(f"{'idx':>4}  {'материал':<38} {'группа':<9} {'metal':>6} {'rough':>6}  "
          f"{'alpha':<6} {'текстура':<28} ноды")
    for idx, mat in enumerate(gltf.get("materials", [])):
        name = mat.get("name", "")
        if not any(name.startswith(p) for p in SUMMARY_PREFIXES):
            continue
        pbr = mat.get("pbrMetallicRoughness", {})
        group = classify(name) or "прибор"
        nodes = use.get(idx, [])
        node_preview = ", ".join(nodes[:3]) + (" ..." if len(nodes) > 3 else "")
        print(f"{idx:>4}  {name:<38} {group:<9} "
              f"{str(pbr.get('metallicFactor')):>6} {str(pbr.get('roughnessFactor')):>6}  "
              f"{str(mat.get('alphaMode', '-')):<6} "
              f"{material_texture(gltf, mat, 'baseColorTexture'):<28} "
              f"{len(nodes)}: {node_preview}")
    print()


def apply_tuning(gltf):
    changed = []
    for mat in gltf.get("materials", []):
        name = mat.get("name", "")
        group = classify(name)
        if group is None:
            continue
        pbr = mat.setdefault("pbrMetallicRoughness", {})
        if group == "пластик":
            target = PLASTIC
        elif group == "металл":
            target = PAINTED_METAL
        else:
            target = GLASS
        old = {k: pbr.get(k) for k in target}
        pbr.update(target)
        # Для стёкол alphaMode=BLEND и alphaFactor сохраняются без изменений
        changed.append((name, group, old, dict(target), mat.get("alphaMode")))
    return changed


def print_changes(changed):
    print("Скорректированные материалы:")
    for name, group, old, new, alpha in changed:
        parts = []
        for key in new:
            parts.append(f"{key}: {old.get(key)} -> {new[key]}")
        alpha_note = f" (alphaMode={alpha}, не изменён)" if alpha else ""
        print(f"  [{group}] {name}: " + "; ".join(parts) + alpha_note)
    print()


def main():
    if not GLTF_PATH.exists():
        print(f"Файл не найден: {GLTF_PATH}")
        return 1

    gltf = load_gltf(GLTF_PATH)
    print_summary(gltf)

    changed = apply_tuning(gltf)
    if not changed:
        print("Подходящие материалы не найдены.")
        return 1
    print_changes(changed)

    backup_path = GLTF_PATH.with_suffix(GLTF_PATH.suffix + ".bak")
    if not backup_path.exists():
        shutil.copy2(GLTF_PATH, backup_path)
        print(f"Резервная копия: {backup_path}")
    else:
        print(f"Резервная копия уже существует: {backup_path}")

    # Сохранение в том же формате, что исходный Blender-экспорт:
    # отступ 2 пробела, кириллица в UTF-8, переводы строк CRLF
    text = json.dumps(gltf, ensure_ascii=False, indent=2)
    text = text.replace("\r\n", "\n").replace("\n", "\r\n") + "\r\n"
    with open(GLTF_PATH, "w", encoding="utf-8", newline="") as f:
        f.write(text)
    print(f"Сохранено: {GLTF_PATH} (материалов изменено: {len(changed)})")
    return 0


if __name__ == "__main__":
    sys.exit(main())
