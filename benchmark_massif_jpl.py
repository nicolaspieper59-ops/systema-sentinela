#!/usr/bin/env python3
"""
SYSTEMA SENTINELA — BENCHMARK DE VALIDATION MASSIF & AUDIT MÉTROLOGIQUE
Vérifie la structure de flux_live.json, la continuité des segments Tchebychev,
et l'écart angulaire topocentrique (en arcsecondes) face au noyau JPL BSP.
"""

import argparse
import json
import sys
import numpy as np
from skyfield.api import load, wgs84
from skyfield.framelib import itrs
from skyfield.positionlib import Geocentric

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

UNIX_EPOCH_JD = 2440587.5
AU_KM = 149597870.7
C_KM_S = 299792.458


def _normaliser_corps_map(data):
    raw = data.get("DATA") if isinstance(data, dict) and isinstance(data.get("DATA"), dict) else data.get("corps", data)
    if not isinstance(raw, dict):
        return {}
    out = {}
    for k, v in raw.items():
        key = str(k).strip().lower()
        if isinstance(v, list):
            out[key] = v
        elif isinstance(v, dict) and isinstance(v.get("segments"), list):
            out[key] = v["segments"]
    return out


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
    manquants = [c for c in CORPS_REQUIS if c not in corps_map or len(corps_map[c]) == 0]
    if manquants:
        print(f"[ERREUR] Corps manquants ou sans segments dans DATA : {manquants}", file=sys.stderr)
        sys.exit(1)

    for nom in CORPS_REQUIS:
        segs = sorted(corps_map[nom], key=lambda s: float(s["t_start"]))
        for idx, s in enumerate(segs):
            t0 = float(s["t_start"])
            t1 = float(s["t_end"])
            if not (np.isfinite(t0) and np.isfinite(t1)) or t1 <= t0:
                print(f"[ERREUR] Segment invalide pour {nom} (t_start={t0}, t_end={t1}).", file=sys.stderr)
                sys.exit(1)
            if idx > 0:
                prev_end = float(segs[idx - 1]["t_end"])
                if abs(t0 - prev_end) > 1e-3:
                    print(f"[AVERTISSEMENT] Écart inter-segments pour {nom} : {t0 - prev_end:.6f} s entre {prev_end} et {t0}.")
        corps_map[nom] = segs

    print(f"[OK] Structure JSON et segments validés ({len(CORPS_REQUIS)} corps canoniques).")
    return data, corps_map


def _evaluer_segments_pos_km(segments, t_arr):
    out = np.full((3, len(t_arr)), np.nan, dtype=np.float64)
    t0_arr = np.array([float(s["t_start"]) for s in segments], dtype=np.float64)
    t1_arr = np.array([float(s["t_end"]) for s in segments], dtype=np.float64)

    for idx, t_val in enumerate(t_arr):
        pos = np.searchsorted(t0_arr, t_val, side="right") - 1
        if pos < 0:
            pos = 0
        elif pos >= len(segments):
            pos = len(segments) - 1
        if idx > 0 and t_val <= t1_arr[idx - 1] and t_val >= t0_arr[idx - 1]:
            pos = idx - 1

        seg = segments[pos]
        t0 = float(seg["t_start"])
        t1 = float(seg["t_end"])
        u = np.clip((2.0 * t_val - (t0 + t1)) / (t1 - t0), -1.0, 1.0)
        out[:, idx] = [
            np.polynomial.chebyshev.chebval(u, seg["cx"]),
            np.polynomial.chebyshev.chebval(u, seg["cy"]),
            np.polynomial.chebyshev.chebval(u, seg["cz"]),
        ]
    return out


def _evaluer_avec_temps_lumiere_km(segments, t_obs_sec, obs_gcrs_km, n_iter=4):
    t_emit = t_obs_sec.copy()
    for _ in range(n_iter):
        pos_emit = _evaluer_segments_pos_km(segments, t_emit)
        dist_km = np.linalg.norm(pos_emit - obs_gcrs_km, axis=0)
        t_emit = t_obs_sec - (dist_km / C_KM_S)
    return _evaluer_segments_pos_km(segments, t_emit)


def _ecart_angulaire_vecteurs_arcsec(v1, v2):
    n1 = np.linalg.norm(v1, axis=0)
    n2 = np.linalg.norm(v2, axis=0)
    cos_ang = np.clip(np.sum(v1 * v2, axis=0) / np.maximum(n1 * n2, 1e-30), -1.0, 1.0)
    return np.degrees(np.arccos(cos_ang)) * 3600.0


def executer_audit_precision(
    corps_map,
    bsp_path="de440s.bsp",
    max_err_arcsec=1.0,
    nb_points=100,
    lat=43.284356,
    lon=5.358507,
    alt=49.8,
    temp_c=None,
    pres_hpa=None,
    time_scale="tt",
    delta_t_sec=69.184,
    light_time=True,
):
    try:
        ts = load.timescale()
        eph = load(bsp_path)
    except Exception as e:
        print(f"[FATAL] Échec du chargement des éphémérides : {e}", file=sys.stderr)
        sys.exit(1)

    earth = eph["earth"]
    station = earth + wgs84.latlon(lat, lon, elevation_m=alt)
    print(f"\n--- AUDIT DE PRÉCISION TOPOCENTRIQUE ({nb_points} POINTS / SEUIL {max_err_arcsec}\") ---")
    print(f"Station : lat={lat:.6f}°, lon={lon:.6f}°, alt={alt:.2f}m | Échelle entrée : {time_scale.upper()} | Temps-lumière : {light_time}")

    pire_erreur_globale = 0.0
    for nom in CORPS_REQUIS:
        segments = corps_map[nom]
        t_min = min(float(s["t_start"]) for s in segments)
        t_max = max(float(s["t_end"]) for s in segments)
        t_samples = np.linspace(t_min, t_max, nb_points)

        t_tt_sec = t_samples if time_scale.lower() == "tt" else (t_samples + float(delta_t_sec))
        times_tt = ts.tt_jd((t_tt_sec / 86400.0) + UNIX_EPOCH_JD)

        obs_gcrs_km = station.at(times_tt).position.km
        if light_time:
            fit_pos_gcrs = _evaluer_avec_temps_lumiere_km(segments, t_tt_sec, obs_gcrs_km)
        else:
            fit_pos_gcrs = _evaluer_segments_pos_km(segments, t_tt_sec)

        fit_topo_gcrs_km = fit_pos_gcrs - obs_gcrs_km

        astrometric = station.at(times_tt).observe(eph[CIBLE_BSP[nom]])
        if temp_c is not None and pres_hpa is not None:
            alt_ref, az_ref, dist_ref = astrometric.apparent().altaz(temperature_C=temp_c, pressure_mbar=pres_hpa)
        else:
            alt_ref, az_ref, dist_ref = astrometric.apparent().altaz()

        fit_topo_itrs = np.zeros_like(fit_topo_gcrs_km)
        for i in range(nb_points):
            g_pos = Geocentric(fit_topo_gcrs_km[:, i:i + 1] / AU_KM, t=times_tt[i])
            fit_topo_itrs[:, i] = g_pos.frame_xyz(itrs).km[:, 0]

        lat_r = np.radians(lat)
        lon_r = np.radians(lon)
        east = np.array([-np.sin(lon_r), np.cos(lon_r), 0.0], dtype=np.float64)
        north = np.array([
            -np.sin(lat_r) * np.cos(lon_r),
            -np.sin(lat_r) * np.sin(lon_r),
            np.cos(lat_r),
        ], dtype=np.float64)
        up = np.array([
            np.cos(lat_r) * np.cos(lon_r),
            np.cos(lat_r) * np.sin(lon_r),
            np.sin(lat_r),
        ], dtype=np.float64)

        az_r = np.radians(az_ref.degrees)
        el_r = np.radians(alt_ref.degrees)
        ref_dir_itrs = (
            np.cos(el_r) * np.sin(az_r)[None, :] * east[:, None]
            + np.cos(el_r) * np.cos(az_r)[None, :] * north[:, None]
            + np.sin(el_r)[None, :] * up[:, None]
        )

        if np.isnan(fit_topo_itrs).any() or np.isnan(ref_dir_itrs).any():
            print(f"[FATAL] Valeurs NaN détectées pour {nom}.", file=sys.stderr)
            sys.exit(1)

        err_vec = _ecart_angulaire_vecteurs_arcsec(fit_topo_itrs, ref_dir_itrs)
        err_arcsec = float(np.max(err_vec))
        pire_erreur_globale = max(pire_erreur_globale, err_arcsec)

        statut = "OK" if err_arcsec <= max_err_arcsec else "DEPASSEMENT"
        print(f" -> {nom:<8} | Err max topo: {err_arcsec:.4f}\" | Dist. moy: {np.mean(dist_ref.au):.4f} UA | {statut}")
        if err_arcsec > max_err_arcsec:
            print(f"[ERREUR] {nom} dépasse le seuil de {max_err_arcsec}\" ({err_arcsec:.4f}\").", file=sys.stderr)
            sys.exit(1)

    print("-------------------------------------------------------------")
    print(f"OK : Pire erreur topocentrique = {pire_erreur_globale:.4f}\" (seuil <= {max_err_arcsec}\").")


def main():
    parser = argparse.ArgumentParser(description="Benchmark CI/CD Systema Sentinela (Topocentrique)")
    parser.add_argument("--json", type=str, default="flux_live.json", help="Fichier flux_live.json")
    parser.add_argument("--bsp", type=str, default="de440s.bsp", help="Noyau JPL BSP")
    parser.add_argument("--max-arcsec", type=float, default=1.0, help="Seuil maximal d'erreur en arcsecondes")
    parser.add_argument("--points", type=int, default=100, help="Nombre de points de contrôle par corps")
    parser.add_argument("--lat", type=float, default=43.284356, help="Latitude station (°)")
    parser.add_argument("--lon", type=float, default=5.358507, help="Longitude station (°)")
    parser.add_argument("--alt", type=float, default=49.8, help="Altitude station (m)")
    parser.add_argument("--temp-c", type=float, default=None, help="Température (°C) optionnelle")
    parser.add_argument("--pres-hpa", type=float, default=None, help="Pression (hPa) optionnelle")
    parser.add_argument("--time-scale", choices=["tt", "utc"], default="tt", help="Échelle des timestamps t_start/t_end")
    parser.add_argument("--delta-t-sec", type=float, default=69.184, help="Décalage TT - UTC en secondes si --time-scale utc")
    parser.add_argument("--no-light-time", action="store_true", help="Désactive la boucle itérative de temps-lumière")
    args = parser.parse_args()

    _, corps_map = verifier_integrite_flux(args.json)
    executer_audit_precision(
        corps_map,
        bsp_path=args.bsp,
        max_err_arcsec=args.max_arcsec,
        nb_points=args.points,
        lat=args.lat,
        lon=args.lon,
        alt=args.alt,
        temp_c=args.temp_c,
        pres_hpa=args.pres_hpa,
        time_scale=args.time_scale,
        delta_t_sec=args.delta_t_sec,
        light_time=not args.no_light_time,
    )


if __name__ == "__main__":
    main()
