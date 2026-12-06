#!/usr/bin/env python3

import argparse
import sys
import json
import time
import os
import traceback
import datetime
import urllib.request
import numpy as np

try:
    from skyfield.api import load, wgs84
except ImportError:
    print("[FATAL] Skyfield introuvable (`pip install skyfield numpy`).", file=sys.stderr)
    sys.exit(1)

CORPS_MAP = {
    "SOLEIL": ["sun", 10],
    "LUNE": ["moon", 301],
    "TERRE": [399, "earth"],
    "MERCURE": ["mercury barycenter", "mercury", 1],
    "VENUS": ["venus barycenter", "venus", 2],
    "MARS": ["mars barycenter", "mars", 4],
    "JUPITER": ["jupiter barycenter", 5],
    "SATURNE": ["saturn barycenter", 6],
    "URANUS": ["uranus barycenter", 7],
    "NEPTUNE": ["neptune barycenter", 8]
}

PAS_HEURES_MAP = {
    "SOLEIL": 1.0 / 60.0, "LUNE": 1.0 / 60.0, "TERRE": 0.5,
    "MERCURE": 0.5, "VENUS": 0.5, "MARS": 0.5,
    "JUPITER": 0.5, "SATURNE": 0.5, "URANUS": 1.0, "NEPTUNE": 1.0
}

RAYONS_EQUATORIAUX_KM = {
    "SOLEIL": 696340.0, "LUNE": 1737.4, "TERRE": 6378.137, "MERCURE": 2439.7, "VENUS": 6051.8,
    "MARS": 3396.2, "JUPITER": 71492.0, "SATURNE": 60268.0, "URANUS": 25559.0, "NEPTUNE": 24764.0
}

DEGRE_TCHEBYCHEV = 16
UA_KM = 149597870.7

def extraire_donnees_iers_finals(fichier_path="finals2000A.all"):
    url_iers = "https://datacenter.iers.org/data/latest/finals2000A.all"
    if not os.path.exists(fichier_path):
        try:
            req = urllib.request.Request(url_iers, headers={'User-Agent': 'SystemaSentinela/1.0'})
            with urllib.request.urlopen(req, timeout=10) as response, open(fichier_path, 'wb') as out_file:
                out_file.write(response.read())
        except Exception:
            pass
    if not os.path.exists(fichier_path):
        return {"xp_arcsec": 0.05, "yp_arcsec": 0.12, "ut1_utc_sec": -0.0547}

    xp, yp, ut1_utc = 0.05, 0.12, -0.0547
    try:
        with open(fichier_path, 'r', encoding='utf-8') as f:
            lines = [line.strip() for line in f if line.strip()]
            if lines:
                last_line = lines[-1]
                if len(last_line) >= 68:
                    xp = float(last_line[18:27]) if last_line[18:27].strip() else xp
                    yp = float(last_line[37:46]) if last_line[37:46].strip() else yp
                    ut1_utc = float(last_line[58:68]) if last_line[58:68].strip() else ut1_utc
    except Exception:
        pass
    return {"xp_arcsec": xp, "yp_arcsec": yp, "ut1_utc_sec": ut1_utc}

def obtenir_astre(eph, noms):
    for nom in noms:
        if nom in eph:
            return eph[nom]
    raise KeyError(f"Astre non trouvé : {noms}")

def generer_ephemerides(lat, lon, alt, nb_jours, bsp_path, fichier_sortie):
    if not os.path.exists(bsp_path):
        raise FileNotFoundError(f"BSP introuvable : {bsp_path}")
    ts = load.timescale()
    eph = load(bsp_path)
    
    # CORRECTIF FONDAMENTAL : Utilisation exclusive du centre géocentrique 399 pour éliminer le biais de parallaxe
    earth = obtenir_astre(eph, [399, "earth"])
    sun_target = obtenir_astre(eph, ["sun", 10])
    observer_topo = earth + wgs84.latlon(lat, lon, elevation_m=alt)

    now_utc = datetime.datetime.now(datetime.timezone.utc)
    midnight_utc = datetime.datetime(now_utc.year, now_utc.month, now_utc.day, tzinfo=datetime.timezone.utc)
    t_skyfield_start = ts.from_datetime(midnight_utc)
    t_start_tt_unix = (t_skyfield_start.tt - 2440587.5) * 86400.0
    t_end_tt_unix = t_start_tt_unix + (nb_jours * 86400.0)

    data_output = {}
    for nom_corps, cibles in CORPS_MAP.items():
        astre = obtenir_astre(eph, cibles)
        pas_sec = PAS_HEURES_MAP.get(nom_corps, 1.0) * 3600.0
        segments = []
        curr_t = t_start_tt_unix
        while curr_t < t_end_tt_unix:
            next_t = min(curr_t + pas_sec, t_end_tt_unix)
            nodes_std = np.cos(np.pi * np.arange(DEGRE_TCHEBYCHEV + 1) / DEGRE_TCHEBYCHEV)
            t_tt_nodes = 0.5 * (next_t - curr_t) * nodes_std + 0.5 * (next_t + curr_t)
            times_nodes = ts.tt_jd((t_tt_nodes / 86400.0) + 2440587.5)

            earth_at = earth.at(times_nodes)
            obs = earth_at.observe(astre)
            pos_km = obs.position.km
            vel_kms = obs.velocity.km_per_s

            segments.append({
                "t_start": float(curr_t), "t_end": float(next_t),
                "cx": [float(v) for v in np.polynomial.chebyshev.chebfit(nodes_std, pos_km[0], DEGRE_TCHEBYCHEV)],
                "cy": [float(v) for v in np.polynomial.chebyshev.chebfit(nodes_std, pos_km[1], DEGRE_TCHEBYCHEV)],
                "cz": [float(v) for v in np.polynomial.chebyshev.chebfit(nodes_std, pos_km[2], DEGRE_TCHEBYCHEV)],
                "cvx": [float(v) for v in np.polynomial.chebyshev.chebfit(nodes_std, vel_kms[0], DEGRE_TCHEBYCHEV)],
                "cvy": [float(v) for v in np.polynomial.chebyshev.chebfit(nodes_std, vel_kms[1], DEGRE_TCHEBYCHEV)],
                "cvz": [float(v) for v in np.polynomial.chebyshev.chebfit(nodes_std, vel_kms[2], DEGRE_TCHEBYCHEV)],
                "rayon_km": float(RAYONS_EQUATORIAUX_KM.get(nom_corps, 0.0))
            })
            curr_t = next_t
        data_output[nom_corps] = segments

    resultat_global = {
        "ALMANACH": {
            "generateur": "Systema Sentinela Sub-Arcsec Engine (Geocentric 399 Fixed)",
            "iers_eop": extraire_donnees_iers_finals()
        },
        "DATA": data_output
    }
    with open(fichier_sortie, "w", encoding="utf-8") as f:
        json.dump(resultat_global, f, separators=(',', ':'), ensure_ascii=False)

def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("lat", type=float)
    parser.add_argument("lon", type=float)
    parser.add_argument("alt", type=float)
    parser.add_argument("--days", type=int, default=7)
    parser.add_argument("--bsp", type=str, default="de440s.bsp")
    parser.add_argument("--out", type=str, default="flux_live.json")
    args = parser.parse_args()
    generer_ephemerides(args.lat, args.lon, args.alt, args.days, args.bsp, args.out)

if __name__ == "__main__":
    main()
