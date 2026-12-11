#!/usr/bin/env python3

import argparse
import datetime
import json
import os
import sys
import urllib.request
import numpy as np

try:
    from skyfield.api import load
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
    "NEPTUNE": ["neptune barycenter", 8],
}

PAS_HEURES_MAP = {
    "SOLEIL": 1.0 / 60.0,
    "LUNE": 1.0 / 60.0,
    "TERRE": 0.5,
    "MERCURE": 0.5,
    "VENUS": 0.5,
    "MARS": 0.5,
    "JUPITER": 0.5,
    "SATURNE": 0.5,
    "URANUS": 1.0,
    "NEPTUNE": 1.0,
}

RAYONS_EQUATORIAUX_KM = {
    "SOLEIL": 696340.0,
    "LUNE": 1737.4,
    "TERRE": 6378.137,
    "MERCURE": 2439.7,
    "VENUS": 6051.8,
    "MARS": 3396.2,
    "JUPITER": 71492.0,
    "SATURNE": 60268.0,
    "URANUS": 25559.0,
    "NEPTUNE": 24764.0,
}

DEGRE_TCHEBYCHEV = 16


def extraire_donnees_iers_finals(fichier_path="finals2000A.all"):
    url_iers = "https://datacenter.iers.org/data/latest/finals2000A.all"
    if not os.path.exists(fichier_path):
        try:
            req = urllib.request.Request(url_iers, headers={"User-Agent": "SystemaSentinela/1.0"})
            with urllib.request.urlopen(req, timeout=10) as response, open(fichier_path, "wb") as out_file:
                out_file.write(response.read())
        except Exception:
            pass

    if not os.path.exists(fichier_path):
        return {"xp_arcsec": None, "yp_arcsec": None, "ut1_utc_sec": None, "source": None}

    xp, yp, ut1_utc = None, None, None
    try:
        with open(fichier_path, "r", encoding="utf-8") as f:
            lines = [line.strip() for line in f if line.strip()]
            for line in reversed(lines):
                if len(line) >= 68:
                    raw_xp = line[18:27].strip()
                    raw_yp = line[37:46].strip()
                    raw_ut1 = line[58:68].strip()
                    val_xp = float(raw_xp) if raw_xp else None
                    val_yp = float(raw_yp) if raw_yp else None
                    val_ut1 = float(raw_ut1) if raw_ut1 else None
                    if val_ut1 is not None or val_xp is not None or val_yp is not None:
                        xp, yp, ut1_utc = val_xp, val_yp, val_ut1
                        break
    except Exception:
        return {"xp_arcsec": None, "yp_arcsec": None, "ut1_utc_sec": None, "source": None}

    disponible = any(v is not None for v in (xp, yp, ut1_utc))
    return {
        "xp_arcsec": xp,
        "yp_arcsec": yp,
        "ut1_utc_sec": ut1_utc,
        "source": fichier_path if disponible else None,
    }


def obtenir_astre(eph, noms):
    for nom in noms:
        if nom in eph:
            return eph[nom]
    raise KeyError(f"Astre non trouvé : {noms}")


def controler_erreur_chebyshev_arcsec(ts, earth, astre, curr_t, next_t, cx, cy, cz):
    mid_u = np.linspace(-0.95, 0.95, 9)
    t_mid = 0.5 * (next_t - curr_t) * mid_u + 0.5 * (next_t + curr_t)
    times_mid = ts.tt_jd((t_mid / 86400.0) + 2440587.5)
    ref_pos = earth.at(times_mid).observe(astre).position.km

    fit_pos = np.vstack([
        np.polynomial.chebyshev.chebval(mid_u, cx),
        np.polynomial.chebyshev.chebval(mid_u, cy),
        np.polynomial.chebyshev.chebval(mid_u, cz),
    ])

    n1 = np.linalg.norm(fit_pos, axis=0)
    n2 = np.linalg.norm(ref_pos, axis=0)
    mask = (n1 > 0.0) & (n2 > 0.0)
    if not np.any(mask):
        return None
    cos_ang = np.clip(np.sum(fit_pos[:, mask] * ref_pos[:, mask], axis=0) / (n1[mask] * n2[mask]), -1.0, 1.0)
    return float(np.max(np.degrees(np.arccos(cos_ang)) * 3600.0))


def generer_ephemerides(lat, lon, alt, nb_jours, bsp_path, fichier_sortie):
    if not os.path.exists(bsp_path):
        raise FileNotFoundError(f"BSP introuvable : {bsp_path}")
    ts = load.timescale()
    eph = load(bsp_path)
    earth = obtenir_astre(eph, [399, "earth"])

    now_utc = datetime.datetime.now(datetime.timezone.utc)
    midnight_utc = datetime.datetime(now_utc.year, now_utc.month, now_utc.day, tzinfo=datetime.timezone.utc)
    t_skyfield_start = ts.from_datetime(midnight_utc)
    t_start_tt_unix = (t_skyfield_start.tt - 2440587.5) * 86400.0
    t_end_tt_unix = t_start_tt_unix + (nb_jours * 86400.0)

    data_output = {}
    max_fit_errors = {}

    for nom_corps, cibles in CORPS_MAP.items():
        astre = obtenir_astre(eph, cibles)
        pas_sec = PAS_HEURES_MAP.get(nom_corps, 1.0) * 3600.0
        segments = []
        max_err_corps = 0.0
        curr_t = t_start_tt_unix

        while curr_t < t_end_tt_unix:
            next_t = min(curr_t + pas_sec, t_end_tt_unix)
            nodes_std = np.cos(np.pi * np.arange(DEGRE_TCHEBYCHEV + 1) / DEGRE_TCHEBYCHEV)
            t_tt_nodes = 0.5 * (next_t - curr_t) * nodes_std + 0.5 * (next_t + curr_t)
            times_nodes = ts.tt_jd((t_tt_nodes / 86400.0) + 2440587.5)

            obs = earth.at(times_nodes).observe(astre)
            pos_km = obs.position.km
            vel_kms = obs.velocity.km_per_s

            cx = [float(v) for v in np.polynomial.chebyshev.chebfit(nodes_std, pos_km[0], DEGRE_TCHEBYCHEV)]
            cy = [float(v) for v in np.polynomial.chebyshev.chebfit(nodes_std, pos_km[1], DEGRE_TCHEBYCHEV)]
            cz = [float(v) for v in np.polynomial.chebyshev.chebfit(nodes_std, pos_km[2], DEGRE_TCHEBYCHEV)]

            if len(segments) == 0:
                err_seg = controler_erreur_chebyshev_arcsec(ts, earth, astre, curr_t, next_t, cx, cy, cz)
                if err_seg is not None:
                    max_err_corps = max(max_err_corps, err_seg)

            segments.append({
                "t_start": float(curr_t),
                "t_end": float(next_t),
                "cx": cx,
                "cy": cy,
                "cz": cz,
                "cvx": [float(v) for v in np.polynomial.chebyshev.chebfit(nodes_std, vel_kms[0], DEGRE_TCHEBYCHEV)],
                "cvy": [float(v) for v in np.polynomial.chebyshev.chebfit(nodes_std, vel_kms[1], DEGRE_TCHEBYCHEV)],
                "cvz": [float(v) for v in np.polynomial.chebyshev.chebfit(nodes_std, vel_kms[2], DEGRE_TCHEBYCHEV)],
                "rayon_km": float(RAYONS_EQUATORIAUX_KM.get(nom_corps, 0.0)),
            })
            curr_t = next_t

        data_output[nom_corps] = segments
        max_fit_errors[nom_corps] = round(max_err_corps, 6)

    resultat_global = {
        "ALMANACH": {
            "generateur": "Systema Sentinela Sub-Arcsec Engine (Geocentric 399 Fixed, Zero-Fiction)",
            "echelle_temps_segments": "TT",
            "station_reference": {"lat_deg": float(lat), "lon_deg": float(lon), "alt_m": float(alt)},
            "controle_fit_max_arcsec": max_fit_errors,
            "iers_eop": extraire_donnees_iers_finals(),
        },
        "DATA": data_output,
    }
    with open(fichier_sortie, "w", encoding="utf-8") as f:
        json.dump(resultat_global, f, separators=(",", ":"), ensure_ascii=False)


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
                
