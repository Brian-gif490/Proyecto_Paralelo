#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BASE_DATA="${1:-$ROOT/data/puntos_yacuiba.csv}"
SIZE_LIST="${SIZE_LIST:-20,100,250}"
NP_LIST="${NP_LIST:-1,2,3,4,6}"
OMP_LIST="${OMP_LIST:-1,2}"
REPEATS="${REPEATS:-2}"
OUT_CSV="${OUT_CSV:-$ROOT/bench_scaling_resultados.csv}"
EXEC_MODE="${EXEC_MODE:-local}"
WORK_DIR="$ROOT/scripts/.bench_tmp"
RESULTS_DIR="$WORK_DIR/results"

trap 'rm -rf "$WORK_DIR"' EXIT

read -r -a MPI_ARGS <<< "${MPIRUN_ARGS:---allow-run-as-root --oversubscribe}"
IFS=',' read -r -a SIZE_VALUES <<< "$SIZE_LIST"
IFS=',' read -r -a NP_VALUES <<< "$NP_LIST"
IFS=',' read -r -a OMP_VALUES <<< "$OMP_LIST"

mkdir -p "$RESULTS_DIR"

python3 - "$BASE_DATA" "$WORK_DIR" "$SIZE_LIST" <<'PY'
import csv
import math
import os
import sys

base_data, work_dir, size_list = sys.argv[1], sys.argv[2], sys.argv[3]
sizes = [int(value) for value in size_list.split(",") if value.strip()]

with open(base_data, newline="", encoding="utf-8") as handle:
    base_rows = list(csv.DictReader(handle))

depot = next((row for row in base_rows if int(row["id"]) == 0), base_rows[0])
depot_lat = float(depot["lat"])
depot_lon = float(depot["lon"])

for size in sizes:
    csv_path = os.path.join(work_dir, f"datos_{size}.csv")
    if size == len(base_rows):
        with open(base_data, encoding="utf-8") as src, open(csv_path, "w", encoding="utf-8") as dst:
            dst.write(src.read())
        continue

    with open(csv_path, "w", newline="", encoding="utf-8") as dst:
        writer = csv.writer(dst)
        writer.writerow(["id", "nombre", "lat", "lon"])
        writer.writerow([0, depot["nombre"], f"{depot_lat:.6f}", f"{depot_lon:.6f}"])
        for idx in range(1, size):
            if idx < len(base_rows):
                row = base_rows[idx]
                writer.writerow([idx, row["nombre"], row["lat"], row["lon"]])
            else:
                angle = 2.0 * math.pi * ((idx * 137.508) % 360.0) / 360.0
                radius = 0.008 + 0.025 * ((idx % 29) / 29.0)
                lat = depot_lat + radius * math.sin(angle)
                lon = depot_lon + radius * math.cos(angle)
                writer.writerow([idx, f"Sector_Sintetico_{idx}", f"{lat:.6f}", f"{lon:.6f}"])
PY

if [[ "$EXEC_MODE" == "docker" ]]; then
  timeout 120s docker compose exec -T master bash -lc 'cd /app && make clean >/dev/null && make >/dev/null'
else
  make -C "$ROOT" >/dev/null
fi

run_sequential() {
  local data_abs="$1"
  local ref_abs="$2"
  if [[ "$EXEC_MODE" == "docker" ]]; then
    local data_rel="${data_abs#"$ROOT"/}"
    local ref_rel="${ref_abs#"$ROOT"/}"
    timeout 180s docker compose exec -T master bash -lc \
      "cd /app && ./bin/tsp_seq '$data_rel' '$ref_rel' >/dev/null"
  else
    "$ROOT/bin/tsp_seq" "$data_abs" "$ref_abs" >/dev/null
  fi
}

run_parallel() {
  local np="$1"
  local omp="$2"
  local data_abs="$3"
  local metrics_abs="$4"
  local ref_abs="$5"
  local log_abs="$6"
  if [[ "$EXEC_MODE" == "docker" ]]; then
    local data_rel="${data_abs#"$ROOT"/}"
    local metrics_rel="${metrics_abs#"$ROOT"/}"
    local ref_rel="${ref_abs#"$ROOT"/}"
    timeout 180s docker compose exec -T master bash -lc \
      "cd /app && OMP_NUM_THREADS=$omp mpirun ${MPIRUN_ARGS[*]} -np $np /app/bin/tsp_mpi '$data_rel' '$metrics_rel' '$ref_rel'" \
      >"$log_abs" 2>&1
  else
    OMP_NUM_THREADS="$omp" mpirun "${MPI_ARGS[@]}" -np "$np" \
      "$ROOT/bin/tsp_mpi" "$data_abs" "$metrics_abs" "$ref_abs" \
      >"$log_abs" 2>&1
  fi
}

for size in "${SIZE_VALUES[@]}"; do
  data_csv="$WORK_DIR/datos_${size}.csv"
  ref_json="$WORK_DIR/ref_${size}.json"
  run_sequential "$data_csv" "$ref_json"

  for omp in "${OMP_VALUES[@]}"; do
    for np in "${NP_VALUES[@]}"; do
      for ((rep = 1; rep <= REPEATS; rep++)); do
        metrics="$RESULTS_DIR/m_n${size}_np${np}_omp${omp}_r${rep}.json"
        log="$RESULTS_DIR/log_n${size}_np${np}_omp${omp}_r${rep}.log"
        run_parallel "$np" "$omp" "$data_csv" "$metrics" "$ref_json" "$log"
      done
    done
  done
done

python3 - "$RESULTS_DIR" "$OUT_CSV" "$SIZE_LIST" "$NP_LIST" "$OMP_LIST" "$REPEATS" <<'PY'
import csv
import json
import os
import statistics
import sys

results_dir, out_csv, size_list, np_list, omp_list, repeats_str = sys.argv[1:7]
sizes = [int(value) for value in size_list.split(",") if value.strip()]
nps = [int(value) for value in np_list.split(",") if value.strip()]
omps = [int(value) for value in omp_list.split(",") if value.strip()]
repeats = int(repeats_str)
base_np, base_omp = nps[0], omps[0]

rows = []
baselines = {}

for size in sizes:
    ref_path = os.path.join(os.path.dirname(results_dir), f"ref_{size}.json")
    with open(ref_path, encoding="utf-8") as handle:
        reference = json.load(handle)
    t1_ms = float(reference["t1_segundos"]) * 1000.0

    for omp in omps:
        for np in nps:
            tp_values = []
            for rep in range(1, repeats + 1):
                path = os.path.join(results_dir, f"m_n{size}_np{np}_omp{omp}_r{rep}.json")
                with open(path, encoding="utf-8") as handle:
                    metrics = json.load(handle)
                tp_ms = float(metrics["tp_segundos"]) * 1000.0
                tp_values.append(tp_ms)
                speedup_t1 = t1_ms / tp_ms if tp_ms > 0 else 0.0
                workers = np * omp
                rows.append({
                    "n_puntos": size,
                    "np": np,
                    "omp_threads": omp,
                    "workers_totales": workers,
                    "rep": rep,
                    "t1_ms": f"{t1_ms:.6f}",
                    "tp_ms": f"{tp_ms:.6f}",
                    "speedup_vs_t1": f"{speedup_t1:.6f}",
                    "eficiencia_vs_t1_pct": f"{speedup_t1 / workers * 100.0:.6f}",
                    "speedup_vs_base": "",
                    "eficiencia_vs_base_pct": "",
                    "verificado": str(bool(metrics.get("verificado", False))).lower(),
                    "hash_verificado": str(bool(metrics.get("hash_verificado", False))).lower(),
                    "convergio": str(bool(metrics.get("convergio", False))).lower(),
                    "distancia_km": metrics.get("distancia_km", ""),
                    "tour_hash": metrics.get("tour_hash", ""),
                })
            if np == base_np and omp == base_omp:
                baselines[size] = statistics.median(tp_values)

for row in rows:
    size = int(row["n_puntos"])
    tp_ms = float(row["tp_ms"])
    workers = int(row["workers_totales"])
    base_ms = baselines.get(size, 0.0)
    if base_ms > 0 and tp_ms > 0:
        speedup = base_ms / tp_ms
        row["speedup_vs_base"] = f"{speedup:.6f}"
        row["eficiencia_vs_base_pct"] = f"{speedup / workers * 100.0:.6f}"

with open(out_csv, "w", newline="", encoding="utf-8") as handle:
    writer = csv.DictWriter(handle, fieldnames=list(rows[0].keys()))
    writer.writeheader()
    writer.writerows(rows)

print(f"CSV: {out_csv}")
for size in sizes:
    base_ms = baselines.get(size, 0.0)
    print(f"--- N={size} | base np={base_np} omp={base_omp}: {base_ms:.4f} ms ---")
    for omp in omps:
        for np in nps:
            values = [
                float(row["tp_ms"])
                for row in rows
                if int(row["n_puntos"]) == size
                and int(row["np"]) == np
                and int(row["omp_threads"]) == omp
            ]
            median_ms = statistics.median(values)
            speedup = base_ms / median_ms if median_ms > 0 else 0.0
            efficiency = speedup / (np * omp) * 100.0
            verified = all(
                row["verificado"] == "true" and row["hash_verificado"] == "true"
                for row in rows
                if int(row["n_puntos"]) == size
                and int(row["np"]) == np
                and int(row["omp_threads"]) == omp
            )
            print(
                f"  np={np} omp={omp} workers={np * omp}: "
                f"Tp={median_ms:.4f} ms | speedup={speedup:.4f}x | "
                f"eficiencia={efficiency:.1f}% | ok={verified}"
            )
PY
