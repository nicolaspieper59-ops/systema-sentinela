#!/usr/bin/env python3
"""
SYSTEMA SENTINELA — MOTEUR MULTIPHYSIQUE DYNAMIQUE (GÉNÉRATEUR TCHEBYCHEV TT)
Calcule les polynômes de Tchebychev (degré 16) sur l'échelle TT à partir de Skyfield / JPL BSP,
contrôle la précision angulaire et cinématique de tous les segments, et produit flux_live.json.
"""

import argparse
import datetime
import json
import os
import sys
import numpy as np

try:
    from skyfield.api import load
except ImportError:
    print("[FATAL] Skyfield est requis (`pip install skyfield numpy`).", file=sys.stderr)
    sys.exit(1)

DEGRE_TCHEBYCHEV = 16
SEUIL_FIT_ARCSEC = 0.05
SEUIL_FIT_VEL_KMS = 1e-4

CORPS_MAP = {
    "soleil": ["sun", 10],
    "lune": ["moon", 301],
    "terre": ["earth", 399],
    "mercure": ["mercury barycenter", "mercury", 1],
    "venus": ["venus barycenter", "venus", 2],
    "mars": ["mars barycenter", "mars", 4],
    "jupiter": ["jupiter barycenter", 5],
    "saturne": ["saturn barycenter", 6],
    "uranus": ["uranus barycenter", 7],
    "neptune": ["neptune barycenter", 8],
}

RAYONS_EQUATORIAUX_KM = {
    "soleil": 696340.0,
    "lune": 1737.4,
    "mercure": 2439.7,
    "venus": 6051.8,
    "terre": 6378.137,
    "mars": 3396.2,
    "jupiter": 71492.0,
    "saturne": 60268.0,
    "uranus": 25559.0,
    "neptune": 24764.0,
}

PAS_HEURES_MAP = {
    "soleil": 1.0 / 60.0,
    "lune": 1.0 / 60.0,
    "terre": 0.5,
    "mercure": 0.5,
    "venus": 0.5,
    "mars": 0.5,
    "jupiter": 0.5,
    "saturne": 0.5,
    "uranus": 1.0,
    "neptune": 1.0,
}


def obtenir_astre_skyfield(eph, alias_list):
    for alias in alias_list:
        if alias in eph:
            return eph[alias]
    raise KeyError(f"Aucun alias trouvé dans le noyau BSP : {alias_list}")


def extraire_donnees_iers_finals(chemin_finals="finals2000A.all"):
    """Lit la dernière ligne non vide d'un fichier IERS finals2000A si présent."""
    eop = {
        "source": "defaut_statique",
        "xp_arcsec": 0.0,
        "yp_arcsec": 0.0,
        "ut1_utc_sec": 0.0,
    }
    if not chemin_finals or not os.path.exists(chemin_finals):
        return eop

    try:
        derniere_ligne = ""
        with open(chemin_finals, "r", encoding="utf-8", errors="ignore") as f:
            for ligne in f:
                if ligne.strip():
                    derniere_ligne = ligne.rstrip("\r\n")
        if len(derniere_ligne) >= 68:
            xp_str = derniere_ligne[18:27].strip()
            yp_str = derniere_ligne[37:46].strip()
            dut1_str = derniere_ligne[58:68].strip()
            if xp_str:
                eop["xp_arcsec"] = float(xp_str)
            if yp_str:
                eop["yp_arcsec"] = float(yp_str)
            if dut1_str:
                eop["ut1_utc_sec"] = float(dut1_str)
            eop["source"] = os.path.basename(chemin_finals)
    except Exception as exc:
        print(f"[AVERTISSEMENT] Lecture EOP ignorée ({chemin_finals}) : {exc}", file=sys.stderr)

    return eop


def fitter_polynome_tchebychev(t_nodes_sec, valeurs_1d, deg=DEGRE_TCHEBYCHEV):
    t0 = float(t_nodes_sec[0])
    t1 = float(t_nodes_sec[-1])
    if t1 <= t0:
        raise ValueError("Fenêtre temporelle Tchebychev invalide (t1 <= t0).")
    # Nœuds de Chebyshev-Gauss-Lobatto normalisés sur [-1, 1]
    k = np.arange(deg + 1, dtype=np.float64)
    u_nodes = -np.cos(np.pi * k / deg)
    t_eval_sec = 0.5 * (t1 - t0) * u_nodes + 0.5 * (t1 + t0)
    val_interp = np.interp(t_eval_sec, t_nodes_sec, valeurs_1d)
    coeffs = np.polynomial.chebyshev.chebfit(u_nodes, val_interp, deg)
    return [float(c) for c in coeffs]


def evaluer_segment_tchebychev(seg, t_sec_array):
    t0 = float(seg["t_start"])
    t1 = float(seg["t_end"])
    u = np.clip((2.0 * t_sec_array - (t0 + t1)) / (t1 - t0), -1.0, 1.0)
    pos_km = np.vstack([
        np.polynomial.chebyshev.chebval(u, seg["cx"]),
        np.polynomial.chebyshev.chebval(u, seg["cy"]),
        np.polynomial.chebyshev.chebval(u, seg["cz"]),
    ])
    vel_kms = np.vstack([
        np.polynomial.chebyshev.chebval(u, seg["cvx"]),
        np.polynomial.chebyshev.chebval(u, seg["cvy"]),
        np.polynomial.chebyshev.chebval(u, seg["cvz"]),
    ])
    return pos_km, vel_kms


def controler_erreur_chebyshev_segment(seg, earth, astre, ts, nb_controle=25):
    t0 = float(seg["t_start"])
    t1 = float(seg["t_end"])
    t_samples_sec = np.linspace(t0, t1, nb_controle)
    pos_fit_km, vel_fit_kms = evaluer_segment_tchebychev(seg, t_samples_sec)

    times_tt = ts.tt_jd((t_samples_sec / 86400.0) + 2440587.5)
    obs = earth.at(times_tt).observe(astre)
    pos_ref_km = obs.position.km
    vel_ref_kms = obs.velocity.km_per_s

    n_fit = np.linalg.norm(pos_fit_km, axis=0)
    n_ref = np.linalg.norm(pos_ref_km, axis=0)
    denom = np.maximum(n_fit * n_ref, 1e-12)
    cos_ang = np.clip(np.sum(pos_fit_km * pos_ref_km, axis=0) / denom, -1.0, 1.0)
    err_pos_arcsec = float(np.max(np.degrees(np.arccos(cos_ang)) * 3600.0))
    err_vel_kms = float(np.max(np.linalg.norm(vel_fit_kms - vel_ref_kms, axis=0)))
    return err_pos_arcsec, err_vel_kms


def generer_segments_corps(nom_corps, eph, earth, ts, t_start_tt_unix, t_end_tt_unix):
    pas_h = PAS_HEURES_MAP.get(nom_corps, 0.5)
    pas_sec = pas_h * 3600.0
    rayon_km = RAYONS_EQUATORIAUX_KM.get(nom_corps, 0.0)
    astre = obtenir_astre_skyfield(eph, CORPS_MAP[nom_corps])

    segments = []
    max_err_pos_arcsec = 0.0
    max_err_vel_kms = 0.0

    cur_t = float(t_start_tt_unix)
    while cur_t < float(t_end_tt_unix) - 1e-9:
        nxt_t = min(cur_t + pas_sec, float(t_end_tt_unix))
        n_nodes = max(DEGRE_TCHEBYCHEV + 1, 33)
        t_nodes_sec = np.linspace(cur_t, nxt_t, n_nodes)
        times_nodes = ts.tt_jd((t_nodes_sec / 86400.0) + 2440587.5)

        obs = earth.at(times_nodes).observe(astre)
        pos_km = obs.position.km
        vel_kms = obs.velocity.km_per_s

        seg = {
            "t_start": float(cur_t),
            "t_end": float(nxt_t),
            "rayon_km": float(rayon_km),
            "cx": fitter_polynome_tchebychev(t_nodes_sec, pos_km[0]),
            "cy": fitter_polynome_tchebychev(t_nodes_sec, pos_km[1]),
            "cz": fitter_polynome_tchebychev(t_nodes_sec, pos_km[2]),
            "cvx": fitter_polynome_tchebychev(t_nodes_sec, vel_kms[0]),
            "cvy": fitter_polynome_tchebychev(t_nodes_sec, vel_kms[1]),
            "cvz": fitter_polynome_tchebychev(t_nodes_sec, vel_kms[2]),
        }

        err_pos, err_vel = controler_erreur_chebyshev_segment(seg, earth, astre, ts)
        max_err_pos_arcsec = max(max_err_pos_arcsec, err_pos)
        max_err_vel_kms = max(max_err_vel_kms, err_vel)

        segments.append(seg)
        cur_t = nxt_t

    return segments, max_err_pos_arcsec, max_err_vel_kms


def executer_generation(
    bsp_path="de440s.bsp",
    output_json="flux_live.json",
    jours=7.0,
    lat=43.284356,
    lon=5.358507,
    alt=49.81,
    finals_path="finals2000A.all",
):
    ts = load.timescale()
    eph = load(bsp_path)
    earth = eph["earth"]

    maintenant_utc = datetime.datetime.now(datetime.timezone.utc)
    t_now = ts.from_datetime(maintenant_utc)
    t_start_tt_unix = float((t_now.tt - 2440587.5) * 86400.0)
    t_end_tt_unix = float(t_start_tt_unix + jours * 86400.0)

    eop = extraire_donnees_iers_finals(finals_path)
    data_bloc = {}
    pire_pos_arcsec = 0.0
    pire_vel_kms = 0.0

    for nom_corps in CORPS_MAP:
        segs, err_pos, err_vel = generer_segments_corps(
            nom_corps, eph, earth, ts, t_start_tt_unix, t_end_tt_unix
        )
        data_bloc[nom_corps] = segs
        pire_pos_arcsec = max(pire_pos_arcsec, err_pos)
        pire_vel_kms = max(pire_vel_kms, err_vel)
        print(
            f"[CORPS] {nom_corps:<8} | {len(segs):>4} segs | "
            f"err_pos={err_pos:.5f}\" | err_vel={err_vel:.2e} km/s"
        )

    payload = {
        "ALMANACH": {
            "genere_utc": maintenant_utc.isoformat(),
            "echelle_temps_segments": "TT",
            "degre_tchebychev": DEGRE_TCHEBYCHEV,
            "station_reference": {"lat": lat, "lon": lon, "alt": alt},
            "controle_fit_max_arcsec": pire_pos_arcsec,
            "controle_fit_max_vel_kms": pire_vel_kms,
            "iers_eop": eop,
        },
        "DATA": data_bloc,
    }

    with open(output_json, "w", encoding="utf-8") as f:
        json.dump(payload, f, separators=(",", ":"))

    print(
        f"[SUCCÈS] {output_json} généré | pire_pos={pire_pos_arcsec:.5f}\" | "
        f"pire_vel={pire_vel_kms:.2e} km/s"
    )
    if pire_pos_arcsec > SEUIL_FIT_ARCSEC or pire_vel_kms > SEUIL_FIT_VEL_KMS:
        print(
            f"[ALERTE] Seuil Tchebychev dépassé (cible <= {SEUIL_FIT_ARCSEC}\" et "
            f"<= {SEUIL_FIT_VEL_KMS:.1e} km/s).",
            file=sys.stderr,
        )

def extraire_eop_pour_mjd(chemin_finals: str, mjd_cible: float) -> dict:
    """Lit finals2000A.all et interpole linéairement (xp, yp, dut1) autour de mjd_cible."""
    lignes_valides = []
    with open(chemin_finals, "r", encoding="utf-8", errors="ignore") as f:
        for ligne in f:
            if len(ligne) < 68:
                continue
            try:
                mjd = float(ligne[7:15].strip())
                xp_arcsec = float(ligne[18:27].strip())
                yp_arcsec = float(ligne[37:46].strip())
                dut1_sec = float(ligne[58:68].strip())
                lignes_valides.append((mjd, xp_arcsec, yp_arcsec, dut1_sec))
            except ValueError:
                continue

    if not lignes_valides:
        return {"mjd": mjd_cible, "xp_arcsec": 0.0, "yp_arcsec": 0.0, "dut1_sec": 0.0, "interpole": False}

    lignes_valides.sort(key=lambda x: x[0])
    if mjd_cible <= lignes_valides[0][0]:
        m0, x0, y0, d0 = lignes_valides[0]
        return {"mjd": m0, "xp_arcsec": x0, "yp_arcsec": y0, "dut1_sec": d0, "interpole": False}
    if mjd_cible >= lignes_valides[-1][0]:
        m1, x1, y1, d1 = lignes_valides[-1]
        return {"mjd": m1, "xp_arcsec": x1, "yp_arcsec": y1, "dut1_sec": d1, "interpole": False}

    for i in range(len(lignes_valides) - 1):
        m0, x0, y0, d0 = lignes_valides[i]
        m1, x1, y1, d1 = lignes_valides[i + 1]
        if m0 <= mjd_cible <= m1:
            alpha = 0.0 if m1 == m0 else (mjd_cible - m0) / (m1 - m0)
            return {
                "mjd": mjd_cible,
                "xp_arcsec": x0 + alpha * (x1 - x0),
                "yp_arcsec": y0 + alpha * (y1 - y0),
                "dut1_sec": d0 + alpha * (d1 - d0),
                "interpole": True,
            }

    return {"mjd": mjd_cible, "xp_arcsec": 0.0, "yp_arcsec": 0.0, "dut1_sec": 0.0, "interpole": False}

def main():
    parser = argparse.ArgumentParser(description="Générateur Tchebychev TT Systema Sentinela")
    parser.add_argument("--bsp", type=str, default="de440s.bsp", help="Noyau JPL BSP")
    parser.add_argument("--out", type=str, default="flux_live.json", help="Fichier JSON de sortie")
    parser.add_argument("--jours", type=float, default=7.0, help="Durée de la fenêtre en jours")
    parser.add_argument("--lat", type=float, default=43.284356, help="Latitude de référence")
    parser.add_argument("--lon", type=float, default=5.358507, help="Longitude de référence")
    parser.add_argument("--alt", type=float, default=49.81, help="Altitude de référence (m)")
    parser.add_argument("--finals", type=str, default="finals2000A.all", help="Fichier IERS finals2000A")
    args = parser.parse_args()

    executer_generation(
        bsp_path=args.bsp,
        output_json=args.out,
        jours=args.jours,
        lat=args.lat,
        lon=args.lon,
        alt=args.alt,
        finals_path=args.finals,
    )


if __name__ == "__main__":
    main()
