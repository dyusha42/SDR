#!/usr/bin/env python3
"""Корреляция принятого сигнала с маркером: кривая, порог и пики на найденных кадрах.
Файл corr.f32 создаёт lab4_rx --corr-out, позиции кадров берутся из frames.csv."""
import argparse
import csv
import os

import numpy as np

from iqtools import finish, get_pyplot

SYM_LEN = 10


def read_curve(path):
    data = np.fromfile(path, dtype=np.float32)
    data = data[: data.size // 2 * 2].reshape(-1, 2)
    return data[:, 0], data[:, 1]   # raw, detector


def read_frame_peaks(path):
    """Индексы выхода фильтра на конце первого символа маркера для каждого найденного кадра."""
    with open(path, encoding="utf-8") as f:
        return np.array([int(r["start_sample"]) + SYM_LEN - 1 for r in csv.DictReader(f)])


def draw_curve(ax, x, raw, det, threshold, peaks):
    ax.plot(x, raw, c="0.65", lw=0.7, label="корреляция без отбраковки")
    ax.plot(x, det, c="tab:red", lw=1.1, label="метрика детектора")
    ax.axhline(threshold, c="k", ls="--", lw=1, label=f"порог {threshold:.2f}")
    inside = peaks[(peaks >= x[0]) & (peaks <= x[-1])]
    ax.plot(inside, det[inside - x[0]], "v", c="tab:green", ms=7, label="найденное начало кадра")
    ax.set_ylim(0, 1.08)
    ax.set_ylabel("коэффициент корреляции")
    ax.grid(alpha=0.4)
    ax.legend(loc="upper right", fontsize=8)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("file", nargs="?", default="build/corr.f32")
    p.add_argument("--frames", help="frames.csv (по умолчанию рядом с corr.f32)")
    p.add_argument("--threshold", type=float, default=0.70)
    p.add_argument("--start", type=int, help="начало общего графика, отсчётов (по умолчанию с первого кадра)")
    p.add_argument("--length", type=int, default=60000)
    p.add_argument("--zoom", type=int, default=1, help="номер кадра для увеличенного графика (с 1)")
    p.add_argument("--save", help="имя PNG-файла")
    a = p.parse_args()
    plt = get_pyplot(a.save)

    raw, det = read_curve(a.file)
    peaks = read_frame_peaks(a.frames or os.path.join(os.path.dirname(os.path.abspath(a.file)), "frames.csv"))
    if peaks.size == 0:
        raise SystemExit("В frames.csv нет кадров")

    lo = max(0, a.start if a.start is not None else int(peaks[0]) - 2000)
    hi = min(raw.size, lo + a.length)
    zc = int(peaks[min(max(a.zoom, 1), peaks.size) - 1])
    zlo, zhi = max(0, zc - 400), min(raw.size, zc + 400)

    fig, (top, bottom) = plt.subplots(2, 1, figsize=(12, 7))
    draw_curve(top, np.arange(lo, hi), raw[lo:hi], det[lo:hi], a.threshold, peaks)
    top.set(title="Корреляция с маркером по записи", xlabel="номер отсчёта")
    draw_curve(bottom, np.arange(zlo, zhi), raw[zlo:zhi], det[zlo:zhi], a.threshold, peaks)
    bottom.set(title=f"Увеличенный участок у кадра {min(max(a.zoom, 1), peaks.size)}: пик = начало кадра", xlabel="номер отсчёта")
    bottom.annotate(f"пик {det[zc]:.2f}", (zc, det[zc]), textcoords="offset points", xytext=(12, -22), fontsize=10)
    finish(fig, plt, a.save)


if __name__ == "__main__":
    main()
