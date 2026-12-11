

Icône PY
validate_jpl_diff
#!/usr/bin/env python3
"""
SYSTEMA SENTINELA — VALIDATEUR CROISÉ RÉEL JPL HORIZONS vs MOTEUR LOCAL (Dynamique)
Compare un export CSV de NASA JPL Horizons avec les éphémérides calculées via Skyfield.
"""

import argparse
import sys
import numpy as np

try:
    from skyfield.api import load, wgs84
except ImportError:
    print("[FATAL] Skyfield introuvable (`pip install skyfield numpy`).", file=sys.stderr)
    sys.exit(1)

CORPS_MAPPING = {
    "soleil": ["sun", 10],
    "sun": ["sun", 10],
    "lune": ["moon", 301],
    "moon": ["moon", 301],
    "mercure": ["mercury barycenter", "mercury", 1],
    "mercury": ["mercury barycenter", "mercury", 1],
    "venus": ["venus barycenter", "venus", 2],
    "mars": ["mars barycenter", "mars", 4],
    "jupiter": ["jupiter barycenter", 5],
    "saturne": ["saturn barycenter", 6],
    "saturn": ["saturn barycenter", 6],
    "uranus": ["uranus barycenter", 7],
    "neptune": ["neptune barycenter", 8],
}


def charger_csv_jpl_horizons(chemin_csv):
    """Lit un fichier CSV exporté depuis NASA JPL Horizons."""
    ephemerides_jpl = []
    en_zone_donnees = False

    try:
        with open(chemin_csv, "r", encoding="utf-8") as f:
            for ligne in f:
                ligne_str = ligne.strip()
                if "$$SOE" in ligne_str:
                    en_zone_donnees = True
                    continue
                if "$$EOE" in ligne_str:
                    en_zone_donnees = False
                    continue

                if en_zone_donnees and ligne_str:
                    colonnes = [c.strip() for c in ligne_str.split(",")]
                    if len(colonnes) >= 4:
                        try:
                            jd_val = float(colonnes[1])
                            az_val = float(colonnes[2])
                            el_val = float(colonnes[3])
                            if not (
                                np.isfinite(jd_val)
                                and np.isfinite(az_val)
                                and np.isfinite(el_val)
                            ):
                                continue
                            ephemerides_jpl.append({
                                "date": colonnes[0],
                                "jd": jd_val,
                                "az": az_val,
                                "el": el_val,
                            })
                        except ValueError:
                            continue
        print(f"[SUCCÈS] {len(ephemerides_jpl)} points de référence JPL chargés depuis {chemin_csv}")
    except Exception as e:
        print(f"[ERREUR] Impossible de lire le fichier CSV JPL : {e}", file=sys.stderr)
        sys.exit(1)

    return ephemerides_jpl


def convertir_jd_vers_timescale(ts, jd_array, jd_scale):
    """Convertit un tableau de dates juliennes selon l'échelle choisie ('tt', 'utc', 'tdb')."""
    echelle = jd_scale.lower()
    if echelle == "tt":
        return ts.tt_jd(jd_array)
    if echelle == "utc":
        return ts.utc_jd(jd_array)
    if echelle == "tdb":
        return ts.tdb_jd(jd_array)
    raise ValueError(f"Échelle JD non prise en charge : {jd_scale}")


def calculer_ecart_angulaire(az1, el1, az2, el2):
    """Calcule l'écart angulaire en arcsecondes entre deux positions."""
    deg2rad = np.pi / 180.0
    phi1, lambda1 = el1 * deg2rad, az1 * deg2rad
    phi2, lambda2 = el2 * deg2rad, az2 * deg2rad

    sin_dphi = np.sin((phi2 - phi1) / 2.0) ** 2
    sin_dlam = np.sin((lambda2 - lambda1) / 2.0) ** 2
    cos_prod = np.cos(phi1) * np.cos(phi2)

    arc = 2.0 * np.arcsin(np.clip(np.sqrt(sin_dphi + cos_prod * sin_dlam), 0.0, 1.0))
    return float(np.degrees(arc) * 3600.0)


def obtenir_astre_eph(eph, noms):
    for nom in noms:
        if nom in eph:
            return eph[nom]
    raise KeyError(f"Astre non trouvé dans le BSP : {noms}")


def executer_validation(
    chemin_csv,
    corps_cible,
    bsp_path="de440s.bsp",
    lat=43.284356,
    lon=5.358507,
    alt=49.8,
    jd_scale="tt",
    seuil_arcsec=1.0,
    temp_c=None,
    pres_hpa=None,
):
    donnees_jpl = charger_csv_jpl_horizons(chemin_csv)
    if not donnees_jpl:
        print("[AVERTISSEMENT] Aucune donnée valide trouvée dans le CSV.")
        return

    try:
        ts = load.timescale(builtin=True)
        eph = load(bsp_path)
    except Exception as e:
        print(f"[ERREUR] Éphémérides BSP introuvables ({bsp_path}) : {e}", file=sys.stderr)
        sys.exit(1)

    earth = eph["earth"]
    noms_cibles = CORPS_MAPPING.get(corps_cible.lower(), [corps_cible.lower()])
    astre = obtenir_astre_eph(eph, noms_cibles)
    station = earth + wgs84.latlon(lat, lon, elevation_m=alt)

    jd_values = np.array([pt["jd"] for pt in donnees_jpl], dtype=np.float64)
    times = convertir_jd_vers_timescale(ts, jd_values, jd_scale)

    astrometric = station.at(times).observe(astre)
    if temp_c is not None and pres_hpa is not None:
        alt_local, az_local, _ = astrometric.apparent().altaz(temperature_C=temp_c, pressure_mbar=pres_hpa)
    else:
        alt_local, az_local, _ = astrometric.apparent().altaz()

    az_sf = az_local.degrees
    alt_sf = alt_local.degrees

    erreurs_arcsec = [
        calculer_ecart_angulaire(pt["az"], pt["el"], float(az_sf[i]), float(alt_sf[i]))
        for i, pt in enumerate(donnees_jpl)
    ]

    if not erreurs_arcsec:
        print("[ERREUR] Aucun calcul n'a pu être effectué.")
        return

    erreur_max = max(erreurs_arcsec)
    erreur_moy = sum(erreurs_arcsec) / len(erreurs_arcsec)

    print(f"\n--- RAPPORT DE VALIDATION : {corps_cible.upper()} ---")
    print(f"Station / Échelle JD     : lat={lat:.6f}°, lon={lon:.6f}°, alt={alt:.2f}m | JD={jd_scale.upper()}")
    print(f"Seuil de tolérance      : {seuil_arcsec:.4f} arcsecondes")
    print(f"Nombre de points comparés : {len(erreurs_arcsec)}")
    print(f"Écart angulaire moyen     : {erreur_moy:.4f} arcsecondes")
    print(f"Écart angulaire maximal   : {erreur_max:.4f} arcsecondes")

    if erreur_max <= seuil_arcsec:
        print(f"OK : Écart maximal <= {seuil_arcsec:.4f} arcsecondes.")
    else:
        print(f"ATTENTION : L'écart maximal ({erreur_max:.4f}\") dépasse le seuil de {seuil_arcsec:.4f}\".")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(
        description="Validateur d'éphémérides dynamique Systema Sentinela vs JPL Horizons"
    )
    parser.add_argument("csv", type=str, help="Chemin vers le fichier CSV exporté depuis JPL Horizons")
    parser.add_argument("--corps", type=str, default="sun", help="Nom du corps (ex: sun, moon, mars, venus, saturn)")
    parser.add_argument("--bsp", type=str, default="de440s.bsp", help="Fichier d'éphémérides JPL BSP")
    parser.add_argument("--lat", type=float, default=43.284356, help="Latitude de la station en degrés décimaux")
    parser.add_argument("--lon", type=float, default=5.358507, help="Longitude de la station en degrés décimaux")
    parser.add_argument("--alt", type=float, default=49.8, help="Altitude de la station en mètres")
    parser.add_argument(
        "--jd-scale",
        type=str,
        default="tt",
        choices=["tt", "utc", "tdb"],
        help="Échelle de temps de la colonne JD du CSV JPL Horizons (tt, utc ou tdb)",
    )
    parser.add_argument("--seuil-arcsec", type=float, default=1.0, help="Seuil maximal accepté en arcsecondes")
    parser.add_argument("--temp-c", type=float, default=None, help="Température (°C) pour réfraction optionnelle")
    parser.add_argument("--pres-hpa", type=float, default=None, help="Pression (hPa / mbar) pour réfraction optionnelle")
    args = parser.parse_args()

    executer_validation(
        args.csv,
        args.corps,
        bsp_path=args.bsp,
        lat=args.lat,
        lon=args.lon,
        alt=args.alt,
        jd_scale=args.jd_scale,
        seuil_arcsec=args.seuil_arcsec,
        temp_c=args.temp_c,
        pres_hpa=args.pres_hpa,
    )
    
