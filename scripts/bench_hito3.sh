#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
DATA_FILE="${1:-$ROOT/data/puntos_yacuiba.csv}"
NP_LIST="${NP_LIST:-1,2,3,4,6}"
REPEATS="${REPEATS:-3}"
OUT_CSV="${OUT_CSV:-$ROOT/bench_hito3_resultados.csv}"
WORK_DIR="$(mktemp -d "${TMPDIR:-/tmp}/tsp-bench.XXXXXX")"

trap 'rm -rf "$WORK_DIR"' EXIT

read -r -a MPI_ARGS <<< "${MPIRUN_ARGS:---allow-run-as-root --oversubscribe}"
IFS=',' read -r -a NP_VALUES <<< "$NP_LIST"

make -C "$ROOT" >/dev/null
"$ROOT/bin/tsp_seq" "$DATA_FILE" "$WORK_DIR/ruta_referencia.json" >/dev/null

for np in "${NP_VALUES[@]}"; do
  for ((rep = 1; rep <= REPEATS; rep++)); do
    metrics="$WORK_DIR/metricas_np${np}_rep${rep}.json"
    log="$WORK_DIR/ejecucion_np${np}_rep${rep}.log"
    mpirun "${MPI_ARGS[@]}" -np "$np" \
      "$ROOT/bin/tsp_mpi" "$DATA_FILE" "$metrics" "$WORK_DIR/ruta_referencia.json" \
      >"$log" 2>&1
  done
done

python3 - "$WORK_DIR" "$OUT_CSV" "$NP_LIST" "$REPEATS" <<'PY'
import csv
import json
import os
import statistics
import sys

work_dir = sys.argv[1]
out_csv = sys.argv[2]
np_values = [int(value) for value in sys.argv[3].split(",")]
repeats = int(sys.argv[4])

with open(os.path.join(work_dir, "ruta_referencia.json"), encoding="utf-8") as handle:
    reference = json.load(handle)

t1_ms = float(reference["t1_segundos"]) * 1000.0
rows = []

for np in np_values:
    for rep in range(1, repeats + 1):
        path = os.path.join(work_dir, f"metricas_np{np}_rep{rep}.json")
        with open(path, encoding="utf-8") as handle:
            metrics = json.load(handle)

        tp_ms = float(metrics["tp_segundos"]) * 1000.0
        speedup_t1 = t1_ms / tp_ms if tp_ms > 0 else 0.0
        rows.append({
            "np": np,
            "rep": rep,
            "tp_ms": f"{tp_ms:.6f}",
            "t1_ms": f"{t1_ms:.6f}",
            "speedup_vs_t1": f"{speedup_t1:.6f}",
            "eficiencia_vs_t1_pct": f"{speedup_t1 / np * 100.0:.6f}",
            "speedup_vs_np1": "",
            "eficiencia_vs_np1_pct": "",
            "verificado": str(bool(metrics.get("verificado", False))).lower(),
            "hash_verificado": str(bool(metrics.get("hash_verificado", False))).lower(),
            "convergio": str(bool(metrics.get("convergio", False))).lower(),
            "tour_hash": metrics.get("tour_hash", ""),
        })

baseline_np = 1 if 1 in np_values else np_values[0]
baseline_times = [
    float(row["tp_ms"])
    for row in rows
    if row["np"] == baseline_np
]
baseline_ms = statistics.median(baseline_times) if baseline_times else 0.0

for row in rows:
    tp_ms = float(row["tp_ms"])
    np_value = int(row["np"])
    if baseline_ms > 0 and tp_ms > 0:
        speedup_np1 = baseline_ms / tp_ms
        row["speedup_vs_np1"] = f"{speedup_np1:.6f}"
        row["eficiencia_vs_np1_pct"] = f"{speedup_np1 / np_value * 100.0:.6f}"

fieldnames = list(rows[0].keys())
with open(out_csv, "w", newline="", encoding="utf-8") as handle:
    writer = csv.DictWriter(handle, fieldnames=fieldnames)
    writer.writeheader()
    writer.writerows(rows)

print(f"Resultados: {out_csv}")
print(f"T1 referencia: {t1_ms:.6f} ms")
print(f"Linea base np={baseline_np}: {baseline_ms:.6f} ms (mediana de {repeats} repeticiones)")

for np in np_values:
    times = [float(row["tp_ms"]) for row in rows if row["np"] == np]
    median_ms = statistics.median(times)
    speedup = baseline_ms / median_ms if baseline_ms > 0 else 0.0
    efficiency = speedup / np * 100.0
    print(f"np={np}: Tp mediano={median_ms:.6f} ms, speedup_vs_np1={speedup:.4f}x, eficiencia={efficiency:.1f}%")
PY
