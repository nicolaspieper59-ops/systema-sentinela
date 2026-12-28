#!/usr/bin/env python3
"""
SYSTEMA SENTINELA — MOTEUR MULTIPHYSIQUE DYNAMIQUE (GÉNÉRATEUR TCHEBYCHEV TT)
Calcule les polynômes de Tchebychev (degré 16) sur l'échelle TT à partir de Skyfield / JPL BSP,
contrôle la précision angulaire, radiale et cinématique de tous les segments, et produit flux_live.json.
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
    "mars": 3396.2,
    "jupiter": 71492.0,
    "saturne": 60268.0,
    "uranus": 25559.0,
    "neptune": 24764.0,
}

PAS_HEURES_MAP = {
    "soleil": 1.0 / 60.0,
    "lune": 1.0 / 60.0,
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
        print(
            f"[AVERTISSEMENT] Fichier IERS absent ({chemin_finals}) : repli sur defaut_statique (0.0).",
            file=sys.stderr,
        )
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


def fitter_valeurs_sur_noeuds_tchebychev(u_nodes, valeurs_1d, deg=DEGRE_TCHEBYCHEV):
    coeffs = np.polynomial.chebyshev.chebfit(u_nodes, valeurs_1d, deg)
    return [float(c) for c in coeffs]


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
    err_dist_km = float(np.max(np.abs(n_fit - n_ref)))

    denom = np.maximum(n_fit * n_ref, 1e-12)
    cos_ang = np.clip(np.sum(pos_fit_km * pos_ref_km, axis=0) / denom, -1.0, 1.0)
    err_pos_arcsec = float(np.max(np.degrees(np.arccos(cos_ang)) * 3600.0))
    err_vel_kms = float(np.max(np.linalg.norm(vel_fit_kms - vel_ref_kms, axis=0)))
    return err_pos_arcsec, err_vel_kms, err_dist_km


def generer_segments_corps(nom_corps, eph, earth, ts, t_start_tt_unix, t_end_tt_unix):
    pas_h = PAS_HEURES_MAP.get(nom_corps, 0.5)
    pas_sec = pas_h * 3600.0
    rayon_km = RAYONS_EQUATORIAUX_KM.get(nom_corps, 0.0)
    astre = obtenir_astre_skyfield(eph, CORPS_MAP[nom_corps])

    k = np.arange(DEGRE_TCHEBYCHEV + 1, dtype=np.float64)
    u_nodes = -np.cos(np.pi * k / DEGRE_TCHEBYCHEV)

    segments = []
    max_err_pos_arcsec = 0.0
    max_err_vel_kms = 0.0
    max_err_dist_km = 0.0

    cur_t = float(t_start_tt_unix)
    while cur_t < float(t_end_tt_unix) - 1e-9:
        nxt_t = min(cur_t + pas_sec, float(t_end_tt_unix))
        t_cheb_sec = 0.5 * (nxt_t - cur_t) * u_nodes + 0.5 * (nxt_t + cur_t)
        times_cheb = ts.tt_jd((t_cheb_sec / 86400.0) + 2440587.5)

        obs = earth.at(times_cheb).observe(astre)
        pos_km = obs.position.km
        vel_kms = obs.velocity.km_per_s

        seg = {
            "t_start": float(cur_t),
            "t_end": float(nxt_t),
            "rayon_km": float(rayon_km),
            "cx": fitter_valeurs_sur_noeuds_tchebychev(u_nodes, pos_km[0]),
            "cy": fitter_valeurs_sur_noeuds_tchebychev(u_nodes, pos_km[1]),
            "cz": fitter_valeurs_sur_noeuds_tchebychev(u_nodes, pos_km[2]),
            "cvx": fitter_valeurs_sur_noeuds_tchebychev(u_nodes, vel_kms[0]),
            "cvy": fitter_valeurs_sur_noeuds_tchebychev(u_nodes, vel_kms[1]),
            "cvz": fitter_valeurs_sur_noeuds_tchebychev(u_nodes, vel_kms[2]),
        }

        err_pos, err_vel, err_dist = controler_erreur_chebyshev_segment(seg, earth, astre, ts)
        max_err_pos_arcsec = max(max_err_pos_arcsec, err_pos)
        max_err_vel_kms = max(max_err_vel_kms, err_vel)
        max_err_dist_km = max(max_err_dist_km, err_dist)

        segments.append(seg)
        cur_t = nxt_t

    return segments, max_err_pos_arcsec, max_err_vel_kms, max_err_dist_km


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
    pire_dist_km = 0.0

    for nom_corps in CORPS_MAP:
        segs, err_pos, err_vel, err_dist = generer_segments_corps(
            nom_corps, eph, earth, ts, t_start_tt_unix, t_end_tt_unix
        )
        data_bloc[nom_corps] = segs
        pire_pos_arcsec = max(pire_pos_arcsec, err_pos)
        pire_vel_kms = max(pire_vel_kms, err_vel)
        pire_dist_km = max(pire_dist_km, err_dist)
        print(
            f"[CORPS] {nom_corps:<8} | {len(segs):>4} segs | "
            f"err_pos={err_pos:.5f}\" | err_vel={err_vel:.2e} km/s | err_dist={err_dist:.4f} km"
        )

    payload = {
        "ALMANACH": {
            "genere_utc": maintenant_utc.isoformat(),
            "time_scale": "TT",
            "echelle_temps_segments": "TT",
            "degre_tchebychev": DEGRE_TCHEBYCHEV,
            "station_reference": {"lat": lat, "lon": lon, "alt": alt},
            "controle_fit_max_arcsec": pire_pos_arcsec,
            "controle_fit_max_vel_kms": pire_vel_kms,
            "controle_fit_max_dist_km": pire_dist_km,
            "iers_eop": eop,
        },
        "DATA": data_bloc,
    }

    with open(output_json, "w", encoding="utf-8") as f:
        json.dump(payload, f, separators=(",", ":"))

    print(
        f"[SUCCÈS] {output_json} généré | pire_pos={pire_pos_arcsec:.5f}\" | "
        f"pire_vel={pire_vel_kms:.2e} km/s | pire_dist={pire_dist_km:.4f} km"
    )
    if pire_pos_arcsec > SEUIL_FIT_ARCSEC or pire_vel_kms > SEUIL_FIT_VEL_KMS:
        print(
            f"[ALERTE] Seuil Tchebychev dépassé (cible <= {SEUIL_FIT_ARCSEC}\" et "
            f"<= {SEUIL_FIT_VEL_KMS:.1e} km/s).",
            file=sys.stderr,
        )
        raise RuntimeError(
            f"Seuil Tchebychev dépassé : pire_pos={pire_pos_arcsec:.5f}\" "
            f"(<= {SEUIL_FIT_ARCSEC}\"), pire_vel={pire_vel_kms:.2e} km/s "
            f"(<= {SEUIL_FIT_VEL_KMS:.1e} km/s)."
        )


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
