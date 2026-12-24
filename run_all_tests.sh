#!/usr/bin/env bash
set -euo pipefail

cd "$(dirname "$0")"

echo "=== Vérification syntaxique Python ==="
python3 - <<'PY'
import ast
from pathlib import Path

for path in (
    Path("dynamic_multiphysics_engine.py"),
    Path("validate_jpl_diff.py"),
    Path("benchmark_massif_jpl.py"),
):
    ast.parse(path.read_text(encoding="utf-8"), filename=str(path))
    print(f"OK : {path}")
PY

echo "=== Vérification syntaxique JavaScript ==="
node --check worker.js
node --check sw.js
node --check wasm_astronomie.js

echo "=== Vérification des fichiers JSON ==="
python3 - <<'PY'
import json
import math
from pathlib import Path

with Path("manifest.json").open(encoding="utf-8") as file:
    manifest = json.load(file)
assert isinstance(manifest, dict), "manifest.json doit contenir un objet JSON"
for key in ("name", "short_name", "start_url", "display"):
    assert isinstance(manifest.get(key), str) and manifest[key], f"Champ manifest invalide : {key}"

with Path("flux_live.json").open(encoding="utf-8") as file:
    flux = json.load(file)
assert isinstance(flux, dict), "flux_live.json doit contenir un objet JSON"
data = flux.get("DATA")
assert isinstance(data, dict) and data, "flux_live.json doit contenir DATA non vide"
for body, segments in data.items():
    assert isinstance(segments, list) and segments, f"Segments absents pour {body}"
    for segment in segments:
        start, end = float(segment["t_start"]), float(segment["t_end"])
        assert math.isfinite(start) and math.isfinite(end) and end > start, f"Bornes invalides pour {body}"
        for axis in ("cx", "cy", "cz"):
            coeffs = segment[axis]
            assert isinstance(coeffs, list) and coeffs, f"Coefficients {axis} absents pour {body}"
            assert all(math.isfinite(float(value)) for value in coeffs), f"Coefficient non fini ({body}.{axis})"

print(f"OK : manifest.json et flux_live.json ({len(data)} corps)")
PY

echo "=== Tous les contrôles disponibles sont passés ==="
