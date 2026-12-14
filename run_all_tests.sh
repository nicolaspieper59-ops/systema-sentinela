#!/usr/bin/env bash
set -euo pipefail

cd "$(dirname "$0")"

echo "=== 1. Tests Python (moteur Tchebychev & flux_live.json) ==="
python3 -m unittest test_dynamic_multiphysics_engine_v2_3.py test_flux_live_schema.py

echo "=== 2. Test C++ (AstroResult & executerCalculOptime) ==="
if [ -f "test_astro_result.cpp" ]; then
    g++ -std=c++17 -O2 -DUNIT_TEST astro_engine_v2_3.cpp test_astro_result.cpp -lm -o /tmp/test_astro_result
    /tmp/test_astro_result
    rm -f /tmp/test_astro_result
else
    echo "Fichier test_astro_result.cpp introuvable, étape C++ ignorée."
fi

echo "=== 3. Tests Node.js (Web Worker messages & WMM-2025 / EGM2008) ==="
node test_worker_messages.mjs
node test_worker_wmm_egm.mjs

echo "=== Tous les tests sont passés avec succès ==="
