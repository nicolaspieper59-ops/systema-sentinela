#!/usr/bin/env python3
"""
SYSTEMA SENTINELA — BENCHMARK DE VALIDATION MASSIF & AUDIT MÉTROLOGIQUE
Vérifie la structure de flux_live.json, l'évaluation des segments Tchebychev,
et l'écart angulaire (en arcsecondes) face au noyau JPL BSP.
"""

import argparse
import json
import sys
import numpy as np
from skyfield.api import load

CORPS_REQUIS = [
    "soleil", "lune", "mercure", "venus", "mars",
    "jupiter", "saturne", "uranus", "neptune"
]

CIBLE_BSP = {
    "soleil": "sun",
    "lune": "moon",
    "mercure": "mercury barycenter",
    "venus": "venus barycenter",
    "mars": "mars barycenter",
    "jupiter": "jupiter barycenter",
    "saturne": "saturn barycenter",
    "uranus": "uranus barycenter",
    "neptune": "neptune barycenter",
}


def _normaliser_corps_map(data):
    raw = data.get("DATA") if isinstance(data, dict) and isinstance(data.get("DATA"), dict) else data.get("corps", data)
    if not isinstance(raw, dict):
        return {}
    return {str(k).strip().lower(): v for k, v in raw.items()}


def verifier_integrite_flux(chemin_json):
    try:
        with open(chemin_json, "r", encoding="utf-8") as f:
            data = json.load(f)
    except Exception as e:
        print(f"[FATAL] Impossible de lire {chemin_json} : {e}", file=sys.stderr)
        sys.exit(1)

    if not isinstance(data, dict) or "DATA" not in data:
        print(f"[ERREUR] Clé 'DATA' manquante dans {chemin_json}.", file=sys.stderr)
        sys.exit(1)

    corps_map = _normaliser_corps_map(data)
    manquants = [c for c in CORPS_REQUIS if c not in corps_map or not isinstance(corps_map[c], list) or len(corps_map[c]) == 0]
    if manquants:
        print(f"[ERREUR] Corps manquants ou sans segments dans DATA : {manquants}", file=sys.stderr)
        sys.exit(1)

    print(f"[OK] Structure JSON validée ({len(CORPS_REQUIS)} corps canoniques avec segments).")
    return data, corps_map


def _evaluer_segment_pos_km(seg, t_sec):
    t0 = float(seg["t_start"])
    t1 = float(seg["t_end"])
    denom = t1 - t0
    if denom <= 0.0:
        raise ValueError("Segment Tchebychev invalide (t_end <= t_start).")
    u = np.clip((2.0 * t_sec - (t0 + t1)) / denom, -1.0, 1.0)
    return np.vstack([
        np.polynomial.chebyshev.chebval(u, seg["cx"]),
        np.polynomial.chebyshev.chebval(u, seg["cy"]),
        np.polynomial.chebyshev.chebval(u, seg["cz"]),
    ])


def executer_audit_precision(corps_map, bsp_path="de440s.bsp", max_err_arcsec=1.0, nb_points=100):
    try:
        ts = load.timescale()
        eph = load(bsp_path)
    except Exception as e:
        print(f"[FATAL] Échec du chargement des éphémérides : {e}", file=sys.stderr)
        sys.exit(1)

    earth = eph["earth"]
    print(f"\n--- AUDIT DE PRÉCISION TCHEBYCHEV ({nb_points} POINTS / SEuil {max_err_arcsec}\") ---")

    pire_erreur_globale = 0.0
    for nom in CORPS_REQUIS:
        segments = corps_map[nom]
        t_min = min(float(s["t_start"]) for s in segments)
        t_max = max(float(s["t_end"]) for s in segments)
        t_samples = np.linspace(t_min, t_max, nb_points)

        fit_pos = np.full((3, nb_points), np.nan)
        for idx, t_val in enumerate(t_samples):
            seg = next((s for s in segments if float(s["t_start"]) <= t_val <= float(s["t_end"])), segments[-1])
            fit_pos[:, idx] = _evaluer_segment_pos_km(seg, t_val)[:, 0]

        times_tt = ts.tt_jd((t_samples / 86400.0) + 2440587.5)
        ref_pos = earth.at(times_tt).observe(eph[CIBLE_BSP[nom]]).position.km

        if np.isnan(fit_pos).any() or np.isnan(ref_pos).any():
            print(f"[FATAL] Valeurs NaN détectées pour {nom}.", file=sys.stderr)
            sys.exit(1)

        n_fit = np.linalg.norm(fit_pos, axis=0)
        n_ref = np.linalg.norm(ref_pos, axis=0)
        cos_ang = np.clip(np.sum(fit_pos * ref_pos, axis=0) / (n_fit * n_ref), -1.0, 1.0)
        err_arcsec = float(np.max(np.degrees(np.arccos(cos_ang)) * 3600.0))
        pire_erreur_globale = max(pire_erreur_globale, err_arcsec)

        statut = "OK" if err_arcsec <= max_err_arcsec else "DEPASSEMENT"
        print(f" -> {nom:<8} | Err max: {err_arcsec:.4f}\" | Dist. moy: {np.mean(n_ref)/149597870.7:.4f} UA | {statut}")
        if err_arcsec > max_err_arcsec:
            print(f"[ERREUR] {nom} dépasse le seuil de {max_err_arcsec}\" ({err_arcsec:.4f}\").", file=sys.stderr)
            sys.exit(1)

    print("-------------------------------------------------------------")
    print(f"OK : Pire erreur mesurée = {pire_erreur_globale:.4f}\" (seuil <= {max_err_arcsec}\").")


def main():
    parser = argparse.ArgumentParser(description="Benchmark CI/CD Systema Sentinela")
    parser.add_argument("--json", type=str, default="flux_live.json", help="Fichier flux_live.json")
    parser.add_argument("--bsp", type=str, default="de440s.bsp", help="Noyau JPL BSP")
    parser.add_argument("--max-arcsec", type=float, default=1.0, help="Seuil maximal d'erreur en arcsecondes")
    parser.add_argument("--points", type=int, default=100, help="Nombre de points de contrôle par corps")
    args = parser.parse_args()

    _, corps_map = verifier_integrite_flux(args.json)
    executer_audit_precision(corps_map, bsp_path=args.bsp, max_err_arcsec=args.max_arcsec, nb_points=args.points)


if __name__ == "__main__":
    main()
