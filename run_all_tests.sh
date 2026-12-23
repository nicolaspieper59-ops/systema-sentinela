#!/usr/bin/env bash
set -euo pipefail

cd "$(dirname "$0")"

echo "=== 1. Tests Python (moteur Tchebychev & flux_live.json) ==="
python3 -m unittest discover -s tests -p 'test_*.py'

echo "=== 2. Syntaxe JavaScript locale ==="
node --check worker.js
node --check sw.js
node --check wasm_astronomie.js

echo "=== Tous les tests disponibles sont passés ==="
