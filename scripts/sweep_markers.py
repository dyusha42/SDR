#!/usr/bin/env python3
"""Сравнение маркеров (m-последовательность и код Баркера) на двух Pluto при ослаблении сигнала.
Для каждой пары (маркер, усиление передатчика) запускает lab3_tx и lab4_rx, считает долю найденных кадров."""
import argparse
import csv
import os
import re
import signal
import subprocess
import time

FRAMES_RE = re.compile(r"Кадров принято верно: (\d+), ошибок CRC / ложных срабатываний: (\d+)")
SNR_RE = re.compile(r"средний SNR: (-?[\d.]+) дБ")


def run_pair(bin_dir, workdir, kind, gain, args):
    """Один замер: передатчик в фоне, приёмник на args.buffers буферов. Возвращает (принято, ложных, SNR)."""
    tx = subprocess.Popen([os.path.join(bin_dir, "lab3_tx"), "--mod", args.mod, "--preamble", kind, "--uri", args.tx_uri,
                           "--tx-gain", str(gain)], cwd=workdir, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        time.sleep(args.warmup)                       # передатчик успевает запуститься
        rx = subprocess.run([os.path.join(bin_dir, "lab4_rx"), "--mod", args.mod, "--preamble", kind, "--uri", args.rx_uri,
                             "--buffers", str(args.buffers)], cwd=workdir, capture_output=True, text=True, timeout=120)
    finally:
        tx.send_signal(signal.SIGINT)
        try:
            tx.wait(timeout=10)
        except subprocess.TimeoutExpired:
            tx.kill()
    frames = FRAMES_RE.search(rx.stdout)
    snr = SNR_RE.search(rx.stdout)
    ok, bad = (int(frames.group(1)), int(frames.group(2))) if frames else (0, 0)
    return ok, bad, float(snr.group(1)) if snr else float("nan")


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--rx-uri", required=True)
    p.add_argument("--tx-uri", required=True)
    p.add_argument("--mod", default="qpsk")
    p.add_argument("--kinds", nargs="+", default=["mseq", "barker"])
    p.add_argument("--gains", nargs="+", type=float, default=[60, 40, 30, 20, 10, 0], help="усиление передатчика, дБ (меньше - слабее сигнал)")
    p.add_argument("--buffers", type=int, default=600, help="сколько буферов принимает приёмник на замер")
    p.add_argument("--warmup", type=float, default=3.0, help="пауза после запуска передатчика, с")
    p.add_argument("--bin-dir", default="build")
    p.add_argument("--csv", default="build/sweep_markers.csv")
    p.add_argument("--save", help="PNG-файл с графиком")
    args = p.parse_args()

    workdir = os.path.join(args.bin_dir, "sweep")
    os.makedirs(workdir, exist_ok=True)
    expected = args.buffers // 10 - 2               # кадр передаётся на каждом 10-м буфере, края записи неполные

    rows = []
    for kind in args.kinds:
        for gain in args.gains:
            ok, bad, snr = run_pair(os.path.abspath(args.bin_dir), workdir, kind, gain, args)
            rate = min(1.0, ok / max(expected, 1))
            rows.append({"marker": kind, "tx_gain": gain, "frames_ok": ok, "false_or_crc": bad, "snr_db": snr, "detection": rate})
            print(f"{kind:7s} tx-gain {gain:5.1f} дБ: принято {ok:3d} из ~{expected}, ложных/CRC {bad:3d}, SNR {snr:5.1f} дБ")
            time.sleep(1.5)                           # платы освобождаются

    with open(args.csv, "w", newline="", encoding="utf-8") as f:
        w = csv.DictWriter(f, fieldnames=list(rows[0].keys()))
        w.writeheader()
        w.writerows(rows)
    print("Таблица сохранена:", args.csv)

    from iqtools import finish, get_pyplot
    plt = get_pyplot(args.save)
    fig, (ax1, ax2) = plt.subplots(1, 2, figsize=(12, 4.5))
    for kind in args.kinds:
        sel = [r for r in rows if r["marker"] == kind]
        ax1.plot([r["tx_gain"] for r in sel], [100 * r["detection"] for r in sel], marker="o", label=kind)
        ax2.plot([r["tx_gain"] for r in sel], [r["false_or_crc"] for r in sel], marker="s", label=kind)
    ax1.set(title="Доля найденных и верно принятых кадров", xlabel="усиление передатчика, дБ", ylabel="%")
    ax2.set(title="Ложные срабатывания и ошибки CRC", xlabel="усиление передатчика, дБ", ylabel="штук")
    for ax in (ax1, ax2):
        ax.invert_xaxis()                             # справа слабее сигнал
        ax.grid(alpha=0.4)
        ax.legend()
    finish(fig, plt, args.save)


if __name__ == "__main__":
    main()
