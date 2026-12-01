import csv
import os
import re
import statistics
import subprocess
import sys

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt

EXE = os.path.abspath("reg_backup.exe")
STUDENT_ID = "016"
SEED = "2552"
COUNTS = [20, 100, 300]
RUNS = 3


def run_cmd(args):
    proc = subprocess.run([EXE] + args, capture_output=True, text=True)
    if proc.returncode != 0:
        print(f"Command failed: {' '.join(args)}", file=sys.stderr)
        print(proc.stdout, file=sys.stderr)
        print(proc.stderr, file=sys.stderr)
        sys.exit(1)
    metrics = {}
    for line in proc.stdout.splitlines():
        if line.startswith("METRIC "):
            for k, v in re.findall(r"(\w+)=([^\s]+)", line[7:]):
                metrics[k] = v
    return metrics


def main():
    os.makedirs("data", exist_ok=True)
    os.makedirs("diagrams", exist_ok=True)

    raw_rows = []
    summary_rows = []

    for count in COUNTS:
        exp_times = []
        imp_times = []
        ver_times = []
        file_sizes = []
        total_keys = 0
        total_diffs = 0
        total_errors = 0

        for run_idx in range(1, RUNS + 1):
            run_id = f"exp_{count}_{run_idx}"
            json_path = f"data/tmp_exp_{count}_{run_idx}.json"
            log_path = "data/experiments.log"

            run_cmd([
                "--mode", "generate",
                "--student-id", STUDENT_ID,
                "--run-id", run_id,
                "--seed", SEED,
                "--count", str(count),
                "--log", log_path
            ])

            m_exp = run_cmd([
                "--mode", "export",
                "--student-id", STUDENT_ID,
                "--run-id", run_id,
                "--file", json_path,
                "--log", log_path
            ])

            m_imp = run_cmd([
                "--mode", "import",
                "--student-id", STUDENT_ID,
                "--run-id", run_id,
                "--file", json_path,
                "--log", log_path
            ])

            m_ver = run_cmd([
                "--mode", "verify",
                "--student-id", STUDENT_ID,
                "--run-id", run_id,
                "--log", log_path
            ])

            run_cmd([
                "--mode", "clean",
                "--student-id", STUDENT_ID,
                "--run-id", run_id,
                "--log", log_path
            ])

            if os.path.exists(json_path):
                os.remove(json_path)

            t_exp = float(m_exp["time_ms"])
            t_imp = float(m_imp["time_ms"])
            t_ver = float(m_ver["time_ms"])
            f_bytes = int(m_exp["file_bytes"])
            keys = int(m_exp["keys"])
            diffs = int(m_ver["diffs"])
            errors = int(m_exp["errors"]) + int(m_imp["errors"]) + int(m_ver["errors"])

            exp_times.append(t_exp)
            imp_times.append(t_imp)
            ver_times.append(t_ver)
            file_sizes.append(f_bytes)
            total_keys = keys
            total_diffs += diffs
            total_errors += errors

            raw_rows.append({
                "values_count": count,
                "run": run_idx,
                "keys": keys,
                "export_ms": f"{t_exp:.3f}",
                "import_ms": f"{t_imp:.3f}",
                "verify_ms": f"{t_ver:.3f}",
                "file_bytes": f_bytes,
                "diffs": diffs,
                "errors": errors
            })

        summary_rows.append({
            "config": f"{count} values",
            "values_count": count,
            "keys": total_keys,
            "export_r1_ms": f"{exp_times[0]:.3f}",
            "export_r2_ms": f"{exp_times[1]:.3f}",
            "export_r3_ms": f"{exp_times[2]:.3f}",
            "export_avg_ms": f"{statistics.mean(exp_times):.3f}",
            "import_r1_ms": f"{imp_times[0]:.3f}",
            "import_r2_ms": f"{imp_times[1]:.3f}",
            "import_r3_ms": f"{imp_times[2]:.3f}",
            "import_avg_ms": f"{statistics.mean(imp_times):.3f}",
            "verify_avg_ms": f"{statistics.mean(ver_times):.3f}",
            "file_bytes": int(statistics.mean(file_sizes)),
            "file_kb": f"{statistics.mean(file_sizes) / 1024.0:.2f}",
            "diffs": total_diffs,
            "errors": total_errors
        })

    with open("data/experiments_raw.csv", "w", newline="", encoding="utf-8") as f:
        writer = csv.DictWriter(f, fieldnames=list(raw_rows[0].keys()))
        writer.writeheader()
        writer.writerows(raw_rows)

    with open("data/experiments_summary.csv", "w", newline="", encoding="utf-8") as f:
        writer = csv.DictWriter(f, fieldnames=list(summary_rows[0].keys()))
        writer.writeheader()
        writer.writerows(summary_rows)

    print("\n=== SUMMARY TABLE ===")
    for r in summary_rows:
        print(
            f"{r['config']:>10} | Export avg: {r['export_avg_ms']:>7} ms "
            f"({r['export_r1_ms']}, {r['export_r2_ms']}, {r['export_r3_ms']}) | "
            f"Import avg: {r['import_avg_ms']:>7} ms "
            f"({r['import_r1_ms']}, {r['import_r2_ms']}, {r['import_r3_ms']}) | "
            f"Size: {r['file_kb']} KB | Diffs: {r['diffs']} | Errors: {r['errors']}"
        )

    xs = [r["values_count"] for r in summary_rows]
    y_exp = [float(r["export_avg_ms"]) for r in summary_rows]
    y_imp = [float(r["import_avg_ms"]) for r in summary_rows]
    y_kb = [float(r["file_kb"]) for r in summary_rows]

    plt.figure(figsize=(8, 5))
    plt.plot(xs, y_exp, marker="o", linewidth=2, label="Экспорт в JSON")
    plt.plot(xs, y_imp, marker="s", linewidth=2, label="Импорт из JSON")
    plt.title("Зависимость времени операций от количества значений реестра")
    plt.xlabel("Количество значений, шт.")
    plt.ylabel("Среднее время выполнения, мс")
    plt.xticks(xs)
    plt.grid(True, linestyle="--", alpha=0.6)
    plt.legend()
    plt.tight_layout()
    plt.savefig("diagrams/chart_time.png", dpi=150)
    plt.close()

    plt.figure(figsize=(8, 5))
    bars = plt.bar([str(x) for x in xs], y_kb, width=0.5, color="#4C78A8")
    for bar, val in zip(bars, y_kb):
        plt.text(bar.get_x() + bar.get_width() / 2.0, val, f"{val:.2f} КБ",
                 ha="center", va="bottom", fontsize=10)
    plt.title("Зависимость объема экспортированного JSON от количества значений")
    plt.xlabel("Количество значений, шт.")
    plt.ylabel("Размер файла JSON, КБ")
    plt.grid(True, axis="y", linestyle="--", alpha=0.6)
    plt.tight_layout()
    plt.savefig("diagrams/chart_size.png", dpi=150)
    plt.close()

    print("\nSaved: data/experiments_raw.csv, data/experiments_summary.csv")
    print("Saved: diagrams/chart_time.png, diagrams/chart_size.png")


if __name__ == "__main__":
    main()