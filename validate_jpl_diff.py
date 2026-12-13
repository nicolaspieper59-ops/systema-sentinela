import argparse
import json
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

UNIX_EPOCH_JD = 2440587.5
AU_KM = 149597870.7
C_KM_S = 299792.458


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


def jd_vers_unix_sec(ts, jd_array, jd_scale):
    """Convertit un tableau JD vers des secondes Unix TT (aligné sur t_start/t_end de flux_live.json)."""
    t = convertir_jd_vers_timescale(ts, jd_array, jd_scale)
    return (t.tt - UNIX_EPOCH_JD) * 86400.0


def calculer_ecart_angulaire(az1, el1, az2, el2):
    """Calcule l'écart angulaire en arcsecondes entre deux directions (az, el) en degrés."""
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


def _extraire_segments_corps(data, corps_cible):
    raw = data.get("DATA") if isinstance(data, dict) and isinstance(data.get("DATA"), dict) else data
    if not isinstance(raw, dict):
        raise ValueError("Structure 'DATA' absente ou invalide dans flux_live.json.")
    corps_map = {str(k).strip().lower(): v for k, v in raw.items()}
    cle = corps_cible.strip().lower()
    if cle not in corps_map:
        raise KeyError(f"Corps '{corps_cible}' absent de DATA.")
    val = corps_map[cle]
    if isinstance(val, list):
        return val
    if isinstance(val, dict) and isinstance(val.get("segments"), list):
        return val["segments"]
    raise ValueError(f"Format de segments invalide pour '{corps_cible}'.")


def _evaluer_chebyshev_3d(seg, t_sec):
    t0 = float(seg["t_start"])
    t1 = float(seg["t_end"])
    if t1 <= t0:
        raise ValueError("Segment Tchebychev invalide (t_end <= t_start).")
    u = np.clip((2.0 * t_sec - (t0 + t1)) / (t1 - t0), -1.0, 1.0)
    return np.array([
        np.polynomial.chebyshev.chebval(u, seg["cx"]),
        np.polynomial.chebyshev.chebval(u, seg["cy"]),
        np.polynomial.chebyshev.chebval(u, seg["cz"]),
    ], dtype=np.float64)


def _refraction_standard_deg(el_deg, temp_c, pres_hpa):
    """Réfraction atmosphérique approchée (Saemundsson/Bennett calibrée) en degrés."""
    if el_deg <= -1.0:
        return 0.0
    el_eff = max(el_deg, 0.5)
    r_arcmin = 1.02 / np.tan(np.radians(el_eff + 10.3 / (el_eff + 5.11)))
    facteur_atm = (pres_hpa / 1010.0) * (283.15 / (273.15 + temp_c))
    return float((r_arcmin * facteur_atm) / 60.0)


def _evaluer_flux_topocentrique(flux_json_path, corps_cible, ts, eph, times, t_unix_sec, lat, lon, alt, temp_c, pres_hpa):
    """Évalue flux_live.json avec temps-lumière et position topocentrique ITRS -> ENU."""
    with open(flux_json_path, "r", encoding="utf-8") as f:
        flux_data = json.load(f)
    segments = _extraire_segments_corps(flux_data, corps_cible)
    if not segments:
        raise ValueError(f"Aucun segment pour '{corps_cible}' dans {flux_json_path}.")
    segments_tries = sorted(segments, key=lambda s: float(s["t_start"]))

    earth = eph["earth"]
    station_itrs = wgs84.latlon(lat, lon, elevation_m=alt).itrs_xyz.au * AU_KM  # (3, N)

    az_out = np.zeros(len(t_unix_sec), dtype=np.float64)
    el_out = np.zeros(len(t_unix_sec), dtype=np.float64)

    lat_r = np.radians(lat)
    lon_r = np.radians(lon)
    # Vecteurs unitaires Est, Nord, Zénith en coordonnées ITRS (X, Y, Z)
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

    # Rotation GCRS -> ITRS via Skyfield (pom/era/nutation/précession)
    gcrs_to_itrs = np.einsum("ij,jkn->ikn", wgs84.latlon(0.0, 0.0).itrs_xyz.rotation_at(times[0]) if False else np.eye(3), np.zeros((3, 3, len(times))))
    _ = gcrs_to_itrs
    # Utilise la transformation officielle de Skyfield vers ITRS à chaque instant
    for i, t_obs_sec in enumerate(t_unix_sec):
        t_single = times[i]
        # Position géocentrique de l'observateur en GCRS (km)
        obs_gcrs_km = (earth + wgs84.latlon(lat, lon, elevation_m=alt)).at(t_single).position.km

        # Temps lumière itératif sur les segments (t_emit = t_obs - tau)
        t_emit_sec = float(t_obs_sec)
        pos_astre_gcrs_km = None
        for _ in range(4):
            seg = next((s for s in segments_tries if float(s["t_start"]) <= t_emit_sec <= float(s["t_end"])), None)
            if seg is None:
                seg = segments_tries[0] if t_emit_sec < float(segments_tries[0]["t_start"]) else segments_tries[-1]
            pos_astre_gcrs_km = _evaluer_chebyshev_3d(seg, t_emit_sec)
            dist_km = float(np.linalg.norm(pos_astre_gcrs_km - obs_gcrs_km))
            t_emit_sec = float(t_obs_sec) - (dist_km / C_KM_S)

        topo_gcrs_km = pos_astre_gcrs_km - obs_gcrs_km
        # Passage GCRS -> ITRS via l'orientation ITRS de la station à t_single
        # On passe par le vecteur unitaire ITRS de la station pour récupérer la matrice GCRS->ITRS
        _ = station_itrs
        # Skyfield: position ITRS d'un vecteur GCRS via position_of / frame
        from skyfield.positionlib import Geocentric
        from skyfield.framelib import itrs
        vec_gcrs = Geocentric(topo_gcrs_km[:, None] / AU_KM, t=t_single)
        topo_itrs_km = vec_gcrs.frame_xyz(itrs).km[:, 0]

        e_comp = float(np.dot(topo_itrs_km, east))
        n_comp = float(np.dot(topo_itrs_km, north))
        u_comp = float(np.dot(topo_itrs_km, up))
        horiz = np.hypot(e_comp, n_comp)

        az_deg = (np.degrees(np.arctan2(e_comp, n_comp))) % 360.0
        el_deg = np.degrees(np.arctan2(u_comp, horiz))
        if temp_c is not None and pres_hpa is not None:
            el_deg += _refraction_standard_deg(el_deg, temp_c, pres_hpa)

        az_out[i] = az_deg
        el_out[i] = el_deg

    return az_out, el_out


def executer_validation(
    chemin_csv,
    corps_cible,
    bsp_path="de440s.bsp",
    flux_json_path=None,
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
        ts = load.timescale()
        eph = load(bsp_path)
    except Exception as e:
        print(f"[ERREUR] Éphémérides BSP introuvables ({bsp_path}) : {e}", file=sys.stderr)
        sys.exit(1)

    jd_values = np.array([pt["jd"] for pt in donnees_jpl], dtype=np.float64)
    times = convertir_jd_vers_timescale(ts, jd_values, jd_scale)

    if flux_json_path:
        t_unix = jd_vers_unix_sec(ts, jd_values, jd_scale)
        az_calc, alt_calc = _evaluer_flux_topocentrique(
            flux_json_path, corps_cible, ts, eph, times, t_unix, lat, lon, alt, temp_c, pres_hpa
        )
        source_label = f"flux_live ({flux_json_path})"
    else:
        earth = eph["earth"]
        noms_cibles = CORPS_MAPPING.get(corps_cible.lower(), [corps_cible.lower()])
        astre = obtenir_astre_eph(eph, noms_cibles)
        station = earth + wgs84.latlon(lat, lon, elevation_m=alt)
        astrometric = station.at(times).observe(astre)
        if temp_c is not None and pres_hpa is not None:
            alt_local, az_local, _ = astrometric.apparent().altaz(temperature_C=temp_c, pressure_mbar=pres_hpa)
        else:
            alt_local, az_local, _ = astrometric.apparent().altaz()
        az_calc = az_local.degrees
        alt_calc = alt_local.degrees
        source_label = f"Skyfield direct ({bsp_path})"

    erreurs_arcsec = [
        calculer_ecart_angulaire(pt["az"], pt["el"], float(az_calc[i]), float(alt_calc[i]))
        for i, pt in enumerate(donnees_jpl)
    ]

    if not erreurs_arcsec:
        print("[ERREUR] Aucun calcul n'a pu être effectué.")
        return

    erreur_max = max(erreurs_arcsec)
    erreur_moy = sum(erreurs_arcsec) / len(erreurs_arcsec)

    print(f"\n--- RAPPORT DE VALIDATION : {corps_cible.upper()} ---")
    print(f"Source évaluée           : {source_label}")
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
    parser.add_argument("--flux-json", type=str, default=None, help="Optionnel : évalue flux_live.json au lieu de Skyfield direct")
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
        flux_json_path=args.flux_json,
        lat=args.lat,
        lon=args.lon,
        alt=args.alt,
        jd_scale=args.jd_scale,
        seuil_arcsec=args.seuil_arcsec,
        temp_c=args.temp_c,
        pres_hpa=args.pres_hpa,
                            )
