#!/usr/bin/env python3
"""Символьная синхронизация Мюллера и Мюллера: смещение отсчёта и ошибка детектора по символам.
Файл timing.csv создаёт lab4_rx."""
import argparse
import csv
from collections import defaultdict

import numpy as np

from iqtools import finish, get_pyplot


def read_timing(path):
    frames = defaultdict(lambda: ([], [], []))
    with open(path, encoding="utf-8") as f:
        for r in csv.DictReader(f):
            k, tau, ted = frames[int(r["frame"])]
            k.append(int(r["k"]))
            tau.append(float(r["tau"]))
            ted.append(float(r["ted"]))
    return {n: tuple(np.array(v) for v in vals) for n, vals in frames.items()}


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("file", nargs="?", default="build/timing.csv")
    p.add_argument("--save", help="имя PNG-файла")
    a = p.parse_args()
    plt = get_pyplot(a.save)

    frames = read_timing(a.file)
    if not frames:
        raise SystemExit("В timing.csv нет данных")

    fig, (top, bottom) = plt.subplots(2, 1, figsize=(12, 7), sharex=True)
    for n, (k, tau, ted) in frames.items():
        top.plot(k, tau, lw=0.9, alpha=0.7)
    longest = max(frames.values(), key=lambda v: v[0].size)
    mean_ted = np.mean([np.pad(v[2], (0, longest[0].size - v[2].size), constant_values=np.nan) for v in frames.values()], axis=0)
    top.axhline(0, c="k", lw=0.6)
    top.set(title=f"Смещение отсчёта по символам данных (кадров: {len(frames)})", ylabel="смещение, отсчётов")
    top.grid(alpha=0.4)
    bottom.plot(longest[0], mean_ted, c="tab:red", marker="o", ms=3)
    bottom.axhline(0, c="k", lw=0.6)
    bottom.set(title="Средняя ошибка детектора Мюллера и Мюллера", xlabel="номер символа в кадре", ylabel="ошибка")
    bottom.grid(alpha=0.4)
    finish(fig, plt, a.save)


if __name__ == "__main__":
    main()
