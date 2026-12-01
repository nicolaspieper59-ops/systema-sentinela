#include <emscripten/emscripten.h>
#include <cmath>
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <vector>

extern "C" {
#include "sofa.h"
#include "sofam.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define DEG2RAD (M_PI / 180.0)
#define RAD2DEG (180.0 / M_PI)
#define UA_EN_METRES 149597870700.0
#define UA_EN_KM 149597870.7
#define VITESSE_LUMIERE_KM_S 299792.458
#define RAYON_SOLEIL_KM 696340.0
#define RAYON_TERRE_KM 6378.137

struct EGMCoeff {
    int n;
    int m;
    double cbar;
    double sbar;
};

static std::vector<EGMCoeff> g_egm_coeffs;
static bool g_egm_loaded = false;

struct alignas(8) AstroResult {
    double azim;
    double elevGeom;
    double elevRefractee;
    double raDeg;
    double decDeg;
    double distUA;
    double leverUT;
    double coucherUT;
    double airMass;
    double irradiance;
    double deltaT;
    double ghaDeg;
    double jde;
    double magnitudeApparente;
    double shadowLength;
    double moonPhasePct;
    double astreAgeDays;
    double crepusculeUT;
    double dureeVisibiliteHeures;
    double angularDiamArcsec;
    double surfaceBrightness;
    double illuminatedFraction;
    double radialVelocityKmS;
    double occultationPct;
    double skyGlowMagArcsec2;
    double astreMeanTimeHours;
    double astreTrueTimeHours;
    double astreEqTempsMin;
    int32_t visibiliteCode;
    int32_t occultationCode;
    int32_t glowTypeCode;
    int32_t padding;
};

EMSCRIPTEN_KEEPALIVE
void chargerCoefficientsEGM(int* n_arr, int* m_arr, double* c_arr, double* s_arr, int count) {
    g_egm_coeffs.clear();
    g_egm_coeffs.reserve(count);
    for (int i = 0; i < count; ++i) {
        g_egm_coeffs.push_back({n_arr[i], m_arr[i], c_arr[i], s_arr[i]});
    }
    g_egm_loaded = true;
}
// Algorithme de Clenshaw pour l'évaluation des polynômes de Tchebychev
inline double evaluerChebyshevC(const double* c, int degre, double x) {
    double b0 = 0.0, b1 = 0.0, b2 = 0.0;
    double twoX = 2.0 * x;
    for (int i = degre; i >= 1; --i) {
        b2 = b1; b1 = b0;
        b0 = twoX * b1 - b2 + c[i];
    }
    return c[0] + x * b0 - b1;
}

// Correction des marées terrestres (IERS Conventions)
extern "C" EMSCRIPTEN_KEEPALIVE
void appliquerMareesTerrestres(
    double latDeg, double lonDeg,
    double moonX_km, double moonY_km, double moonZ_km,
    double sunX_km, double sunY_km, double sunZ_km,
    double* xObsM, double* yObsM, double* zObsM
) {
    if (!xObsM || !yObsM || !zObsM) return;
    const double h2 = 0.6078, l2 = 0.0847;
    const double GM_earth = 3.986004415e14, GM_moon = 4.9028e12, GM_sun = 1.32712440018e20;
    
    double phi = latDeg * (3.141592653589793 / 180.0);
    double r0 = std::sqrt((*xObsM)*(*xObsM) + (*yObsM)*(*yObsM) + (*zObsM)*(*zObsM));
    if (r0 < 1000.0) return;
    double ux = (*xObsM)/r0, uy = (*yObsM)/r0, uz = (*zObsM)/r0;

    auto appliquerTidal = [&](double cx, double cy, double cz, double gm) {
        double rx = (cx * 1000.0) - *xObsM, ry = (cy * 1000.0) - *yObsM, rz = (cz * 1000.0) - *zObsM;
        double dist = std::sqrt(rx*rx + ry*ry + rz*rz);
        if (dist < 1.0) return;
        double dx = rx/dist, dy = ry/dist, dz = rz/dist;
        double d_geo = std::sqrt(cx*cx + cy*cy + cz*cz) * 1000.0;
        double ratio = (gm / GM_earth) * std::pow(r0 / d_geo, 3);
        double cosPsi = dx * ux + dy * uy + dz * uz;
        double P2 = 3.0 * (cosPsi * cosPsi) - 1.0;
        
        double dr = r0 * ratio * (h2 * 0.5 * P2 + (h2 - 2.0 * l2) * cosPsi);
        double dh = r0 * ratio * l2 * (3.0 * cosPsi);
        
        *xObsM += dr * ux + dh * (dx - cosPsi * ux);
        *yObsM += dr * uy + dh * (dy - cosPsi * uy);
        *zObsM += dr * uz + dh * (dz - cosPsi * uz);
    };

    appliquerTidal(moonX_km, moonY_km, moonZ_km, GM_moon);
    appliquerTidal(sunX_km, sunY_km, sunZ_km, GM_sun);
}

EMSCRIPTEN_KEEPALIVE
void evaluerSegmentTchebychev(
    double tSec, double tStart, double tEnd,
    const double* cx, const double* cy, const double* cz,
    const double* cvx, const double* cvy, const double* cvz,
    int degre, double* outPosVel
) {
    double x = (2.0 * tSec - (tStart + tEnd)) / (tEnd - tStart);
    x = std::fmax(-1.0, std::fmin(1.0, x));
    outPosVel[0] = evaluerChebyshev(cx, degre, x);
    outPosVel[1] = evaluerChebyshev(cy, degre, x);
    outPosVel[2] = evaluerChebyshev(cz, degre, x);
    outPosVel[3] = evaluerChebyshev(cvx, degre, x);
    outPosVel[4] = evaluerChebyshev(cvy, degre, x);
    outPosVel[5] = evaluerChebyshev(cvz, degre, x);
}

EMSCRIPTEN_KEEPALIVE
double calculerOndulationGeoideEGM(double latDeg, double lonDeg) {
    if (!g_egm_loaded || g_egm_coeffs.empty()) {
        double phi = latDeg * DEG2RAD;
        double lam = lonDeg * DEG2RAD;
        return 18.5 * std::sin(2.0 * phi) * std::cos(lam - 0.25);
    }

    double phi = latDeg * DEG2RAD;
    double lam = lonDeg * DEG2RAD;
    double sinPhi = std::sin(phi);
    double cosPhi = std::cos(phi);

    double GM = 3.986004415e14;
    double R_mean = 6378137.0;
    double gamma = 9.780327;
    double N_sum = 0.0;
    int N_MAX_EVAL = 180;

    std::vector<std::vector<double>> P(N_MAX_EVAL + 1, std::vector<double>(N_MAX_EVAL + 1, 0.0));
    P[0][0] = 1.0;

    double schmidtFactor = 1.0;
    for (int n = 1; n <= N_MAX_EVAL; n++) {
        for (int m = 0; m <= n; m++) {
            if (n == m && m > 0) {
                schmidtFactor *= std::sqrt((double)(2 * m - 1) / (2 * m));
                P[n][n] = cosPhi * P[n - 1][n - 1] * schmidtFactor;
            } else if (n == 1 && m == 0) {
                P[1][0] = sinPhi * P[0][0];
            } else if (n > m) {
                double k_nm = (double)((n - 1)*(n - 1) - m*m) / ((2*n - 1)*(2*n - 3));
                P[n][m] = sinPhi * P[n - 1][m] - std::sqrt(k_nm) * P[n - 2][m];
            }
        }
    }

    for (const auto& coeff : g_egm_coeffs) {
        int n = coeff.n;
        int m = coeff.m;
        if (n > N_MAX_EVAL) continue;
        double pVal = P[n][m];
        double cosM = std::cos(m * lam);
        double sinM = std::sin(m * lam);
        N_sum += (coeff.cbar * cosM + coeff.sbar * sinM) * pVal;
    }

    return (GM / (R_mean * gamma)) * N_sum;
}

inline double calculerRefractionRigoureuse(double elevGeomDeg, double tempC, double presHpa, double humiditePct, double altM) {
    if (elevGeomDeg < -2.0) return elevGeomDeg;
    double T_K = tempC + 273.15;
    double e_s = 6.1078 * std::exp((17.27 * tempC) / (tempC + 237.3));
    double e = e_s * (std::fmax(0.0, std::min(100.0, humiditePct)) / 100.0);

    double refa_rad, refb_rad;
    iauRefco(presHpa, tempC, std::fmax(0.0, std::min(1.0, humiditePct / 100.0)), 0.55, &refa_rad, &refb_rad);

    double zObsDeg = 90.0 - elevGeomDeg;
    double zObsRad = zObsDeg * DEG2RAD;
    if (zObsRad <= 0.0) return elevGeomDeg;

    double tanZ = std::tan(zObsRad);
    double rRad = 0.0;

    if (zObsDeg <= 75.0) {
        rRad = refa_rad * tanZ + refb_rad * tanZ * tanZ * tanZ;
    } else if (zObsDeg <= 89.5) {
        double cotZ = 1.0 / tanZ;
        rRad = refa_rad * (cotZ + 0.0385 * std::pow(cotZ, 3)) + refb_rad * std::pow(cotZ, 5);
    } else {
        double scaleHeight = 7.35 + (tempC / 30.0);
        double earthRadiusKm = 6378.137 + (altM / 1000.0);
        double apparentRadiusCorrection = std::sqrt(2.0 * scaleHeight / earthRadiusKm);
        rRad = (refa_rad / (tanZ + apparentRadiusCorrection * 3.6)) + (0.016 * (90.0 - zObsDeg) * DEG2RAD);
    }

    double rDeg = rRad * RAD2DEG;
    return std::fmax(-90.0, std::fmin(90.0, elevGeomDeg + rDeg));
}

inline double normaliserDegres(double deg) {
    double res = std::fmod(deg, 360.0);
    return res < 0.0 ? res + 360.0 : res;
}

inline double separationAngulaireArcsec(double ra1Deg, double dec1Deg, double ra2Deg, double dec2Deg) {
    double a1 = ra1Deg * DEG2RAD, d1 = dec1Deg * DEG2RAD;
    double a2 = ra2Deg * DEG2RAD, d2 = dec2Deg * DEG2RAD;
    double dAlpha = a1 - a2;
    double num = std::hypot(
        std::cos(d2) * std::sin(dAlpha),
        std::cos(d1) * std::sin(d2) - std::sin(d1) * std::cos(d2) * std::cos(dAlpha)
    );
    double den = std::sin(d1) * std::sin(d2) + std::cos(d1) * std::cos(d2) * std::cos(dAlpha);
    return std::atan2(num, den) * RAD2DEG * 3600.0;
}

inline double calculerFractionRecouvrementDisques(double d, double r1, double r2) {
    if (d >= r1 + r2) return 0.0;
    if (d <= std::abs(r1 - r2)) {
        double rMin = std::min(r1, r2);
        return (rMin * rMin) / (r1 * r1);
    }
    double r1_2 = r1 * r1;
    double r2_2 = r2 * r2;
    double d_2  = d * d;
    double alpha = std::acos(std::fmax(-1.0, std::fmin(1.0, (d_2 + r1_2 - r2_2) / (2.0 * d * r1))));
    double beta  = std::acos(std::fmax(-1.0, std::fmin(1.0, (d_2 + r2_2 - r1_2) / (2.0 * d * r2))));
    double aireIntersection = r1_2 * alpha + r2_2 * beta 
                            - 0.5 * std::sqrt(std::fmax(0.0, (-d + r1 + r2) * (d + r1 - r2) * (d - r1 + r2) * (d + r1 + r2)));
    return std::fmax(0.0, std::fmin(1.0, aireIntersection / (M_PI * r1_2)));
}

EMSCRIPTEN_KEEPALIVE
void calculerParametresSiderauxEtSolaires(double timestampSec, double lonDeg, double deltaTSeconds, double* metricsPtr) {
    if (!metricsPtr) return;
    double dj1 = 2440587.5;
    double ttSec = timestampSec + 69.184;
    double ut1Sec = ttSec - deltaTSeconds;
    double ut2 = ut1Sec / 86400.0;
    double tt2 = ttSec / 86400.0;

    double epsA = iauObl06(dj1, tt2);
    double obliquiteDeg = epsA * RAD2DEG;
    double gastRad = iauGst06a(dj1, ut2, dj1, tt2);
    double gastDeg = normaliserDegres(gastRad * RAD2DEG);
    double lstDeg = normaliserDegres(gastDeg + lonDeg);

    double T = (dj1 + tt2 - 2451545.0) / 36525.0;
    double l0 = normaliserDegres(280.4664567 + 36000.76982779 * T + 0.0003032 * T * T);
    double m = normaliserDegres(357.52911 + 35999.05029 * T - 0.0001537 * T * T);
    double c = (1.914602 - 0.004817 * T - 0.000014 * T * T) * std::sin(m * DEG2RAD) 
             + (0.019993 - 0.000101 * T) * std::sin(2.0 * m * DEG2RAD)
             + 0.000289 * std::sin(3.0 * m * DEG2RAD);
    double sunTrueLong = normaliserDegres(l0 + c);

    double lRad = sunTrueLong * DEG2RAD;
    double raSunRad = std::atan2(std::cos(epsA) * std::sin(lRad), std::cos(lRad));
    double raSunDeg = normaliserDegres(raSunRad * RAD2DEG);

    double eqTempsMin = (l0 - raSunDeg) * 4.0;
    if (eqTempsMin > 20.0) eqTempsMin -= 1440.0;
    if (eqTempsMin < -20.0) eqTempsMin += 1440.0;

    metricsPtr[0] = eqTempsMin;
    metricsPtr[1] = obliquiteDeg;
    metricsPtr[2] = sunTrueLong;
    metricsPtr[3] = gastDeg;
    metricsPtr[4] = lstDeg;
}

EMSCRIPTEN_KEEPALIVE
void calculerDepuisECEF(
    double xICRF_km, double yICRF_km, double zICRF_km,
    double vx_km_s, double vy_km_s, double vz_km_s,
    double earthVx_km_s, double earthVy_km_s, double earthVz_km_s,
    double latDeg, double lonDeg, double altM,
    double eraRad, double xpSec, double ypSec,
    double tempC, double presHpa, double humiditePct, double extinctionCoeff,
    double magBruteAstre, int32_t corpsType,
    double dSunAstroUA, double dSunEarthUA, double rayonAstreKm,
    double periodDays, double eccentricity, double obliquityDeg, double sunLongDeg,
    double sunX_km, double sunY_km, double sunZ_km,
    double timestampSec,
    double deltaTSeconds,
    AstroResult* result
) {
    if (!result) return;
    std::memset(result, 0, sizeof(AstroResult));

    if (std::abs(xICRF_km) < 1e-6 && std::abs(yICRF_km) < 1e-6 && std::abs(zICRF_km) < 1e-6) {
        result->visibiliteCode = 0;
        return; 
    }

    double distKm = std::sqrt(xICRF_km * xICRF_km + yICRF_km * yICRF_km + zICRF_km * zICRF_km);
    double distAU = distKm / UA_EN_KM;

    double pnat[3] = { xICRF_km / UA_EN_KM, yICRF_km / UA_EN_KM, zICRF_km / UA_EN_KM };
    double pld[3] = { pnat[0], pnat[1], pnat[2] };

    if (corpsType != 1 && distAU > 0.0 && dSunEarthUA > 0.0) {
        double pDir[3] = { xICRF_km / distKm, yICRF_km / distKm, zICRF_km / distKm };
        double sunDirUnitaire[3] = { sunX_km / (dSunEarthUA * UA_EN_KM), sunY_km / (dSunEarthUA * UA_EN_KM), sunZ_km / (dSunEarthUA * UA_EN_KM) };
        double eVec[3] = { -sunDirUnitaire[0], -sunDirUnitaire[1], -sunDirUnitaire[2] };
        double pDeflDir[3];
        iauLd(1.0, pDir, pDir, eVec, dSunEarthUA, 1e-6, pDeflDir);
        pld[0] = pDeflDir[0] * distAU;
        pld[1] = pDeflDir[1] * distAU;
        pld[2] = pDeflDir[2] * distAU;
    }

    double phi = latDeg * DEG2RAD;
    double lambda = lonDeg * DEG2RAD;
    double a = 6378137.0;
    double f = 1.0 / 298.257223563;
    double e2 = f * (2.0 - f);

    double N_obs = a / std::sqrt(1.0 - e2 * std::sin(phi) * std::sin(phi));
    double xObsM = (N_obs + altM) * std::cos(phi) * std::cos(lambda);
    double yObsM = (N_obs + altM) * std::cos(phi) * std::sin(lambda);
    double zObsM = (N_obs * (1.0 - e2) + altM) * std::sin(phi);

    double dj1 = 2440587.5;
    double tt2 = (timestampSec + 69.184) / 86400.0;
    double ut2 = (timestampSec + 69.184 - deltaTSeconds) / 86400.0;
    double xpRad = xpSec * DEG2RAD / 3600.0;
    double ypRad = ypSec * DEG2RAD / 3600.0;

    double rc2t[3][3];
    iauC2t06a(dj1, ut2, dj1, tt2, xpRad, ypRad, rc2t);

    double omegaEarth = 7.292115e-5;
    double vx_itrs = -omegaEarth * (yObsM / 1000.0);
    double vy_itrs =  omegaEarth * (xObsM / 1000.0);
    double vz_itrs =  0.0;

    double vx_diurne_gcrs = rc2t[0][0] * vx_itrs + rc2t[1][0] * vy_itrs + rc2t[2][0] * vz_itrs;
    double vy_diurne_gcrs = rc2t[0][1] * vx_itrs + rc2t[1][1] * vy_itrs + rc2t[2][1] * vz_itrs;
    double vz_diurne_gcrs = rc2t[0][2] * vx_itrs + rc2t[1][2] * vy_itrs + rc2t[2][2] * vz_itrs;

    double v[3] = {
        (earthVx_km_s + vx_diurne_gcrs) / VITESSE_LUMIERE_KM_S,
        (earthVy_km_s + vy_diurne_gcrs) / VITESSE_LUMIERE_KM_S,
        (earthVz_km_s + vz_diurne_gcrs) / VITESSE_LUMIERE_KM_S
    };

    double bbr = std::sqrt(v[0]*v[0] + v[1]*v[1] + v[2]*v[2]);
    double bm1 = std::sqrt(std::fmax(0.0, 1.0 - bbr * bbr));
    double pabr[3];
    iauAb(pld, v, distAU, bm1, pabr);

    double xGCRS = pabr[0] * UA_EN_KM;
    double yGCRS = pabr[1] * UA_EN_KM;
    double zGCRS = pabr[2] * UA_EN_KM;

    double xECEF = rc2t[0][0] * xGCRS + rc2t[0][1] * yGCRS + rc2t[0][2] * zGCRS;
    double yECEF = rc2t[1][0] * xGCRS + rc2t[1][1] * yGCRS + rc2t[1][2] * zGCRS;
    double zECEF = rc2t[2][0] * xGCRS + rc2t[2][1] * yGCRS + rc2t[2][2] * zGCRS;

    double dx = xECEF - (xObsM / 1000.0);
    double dy = yECEF - (yObsM / 1000.0);
    double dz = zECEF - (zObsM / 1000.0);

    double distKmTop = std::sqrt(dx * dx + dy * dy + dz * dz);
    result->distUA = distKmTop / UA_EN_KM; 

    double rc2i[3][3];
    iauC2i06a(dj1, tt2, rc2i);
    double xCIRS = rc2i[0][0] * xGCRS + rc2i[0][1] * yGCRS + rc2i[0][2] * zGCRS;
    double yCIRS = rc2i[1][0] * xGCRS + rc2i[1][1] * yGCRS + rc2i[1][2] * zGCRS;
    double zCIRS = rc2i[2][0] * xGCRS + rc2i[2][1] * yGCRS + rc2i[2][2] * zGCRS;

    double eo = iauEo06a(dj1, tt2);
    double normCIRS = std::sqrt(xCIRS * xCIRS + yCIRS * yCIRS + zCIRS * zCIRS);
    double raCIRS = std::atan2(yCIRS, xCIRS);
    result->raDeg = normaliserDegres((raCIRS - eo) * RAD2DEG);
    result->decDeg = (normCIRS > 0.0) ? std::asin(std::fmax(-1.0, std::min(1.0, zCIRS / normCIRS))) * RAD2DEG : 0.0;
    result->ghaDeg = normaliserDegres((eraRad * RAD2DEG) - result->raDeg);
    result->deltaT = deltaTSeconds;
    result->jde = dj1 + tt2;

    if (distKm > 0.0) {
        result->radialVelocityKmS = (xICRF_km * vx_km_s + yICRF_km * vy_km_s + zICRF_km * vz_km_s) / distKm;
    }

    double E = -std::sin(lambda) * dx + std::cos(lambda) * dy;
    double N_top = -std::sin(phi) * std::cos(lambda) * dx - std::sin(phi) * std::sin(lambda) * dy + std::cos(phi) * dz;
    double U = std::cos(phi) * std::cos(lambda) * dx + std::cos(phi) * std::sin(lambda) * dy + std::sin(phi) * dz;

    result->azim = normaliserDegres(std::atan2(E, N_top) * RAD2DEG);
    double rhoHoriz = std::sqrt(E * E + N_top * N_top);
    result->elevGeom = std::fmax(-90.0, std::fmin(90.0, std::atan2(U, rhoHoriz) * RAD2DEG));

    double rKm = (rayonAstreKm > 0.0) ? rayonAstreKm : (corpsType == 1 ? RAYON_SOLEIL_KM : 1737.4);
    if (distKmTop > 0.0) {
        result->angularDiamArcsec = (2.0 * std::asin(std::fmin(1.0, rKm / distKmTop))) * RAD2DEG * 3600.0;
    }

    if (result->elevGeom > -5.0) {
        result->elevRefractee = calculerRefractionRigoureuse(result->elevGeom, tempC, presHpa, humiditePct, altM);
    } else {
        result->elevRefractee = result->elevGeom;
    }

    if (result->elevRefractee > 0.0) {
        double elevRad = result->elevRefractee * DEG2RAD;
        double airMassStd = 1.0 / (std::sin(elevRad) + 0.50572 * std::pow(6.07995 + std::fmax(0.0, result->elevRefractee), -1.6364));
        result->airMass = airMassStd * (presHpa / 1013.25);
    } else {
        result->airMass = -1.0; 
    }

    result->magnitudeApparente = magBruteAstre + (extinctionCoeff * std::fmax(0.0, result->airMass));
}

// Correction des marées terrestres (Solid Earth Tides - IERS)
// Modifie directement les coordonnées ECEF de l'observateur (en mètres)
EMSCRIPTEN_KEEPALIVE
void appliquerMareesTerrestres(
    double latDeg, double lonDeg, double altM,
    double moonX_km, double moonY_km, double moonZ_km,
    double sunX_km, double sunY_km, double sunZ_km,
    double* xObsM, double* yObsM, double* zObsM
) {
    if (!xObsM || !yObsM || !zObsM) return;

    // Constantes géodésiques et élastiques (Nombres de Love h2 et l2)
    const double h2 = 0.6078;
    const double l2 = 0.0847;
    const double GM_earth = 3.986004415e14;
    const double GM_moon  = 4.9028e12;
    const double GM_sun   = 1.32712440018e20;

    double phi = latDeg * DEG2RAD;
    double lam = lonDeg * DEG2RAD;
    double cosPhi = std::cos(phi), sinPhi = std::sin(phi);

    double x0 = *xObsM;
    double y0 = *yObsM;
    double z0 = *zObsM;
    double r0 = std::sqrt(x0 * x0 + y0 * y0 + z0 * z0);
    if (r0 < 1000.0) return;

    // Vecteur unitaire zénithal de la station
    double ux = x0 / r0, uy = y0 / r0, uz = z0 / r0;

    // Lambda interne pour accumuler l'effet gravitationnel tidal d'un corps perturbateur
    auto calculerDeplacementTidal = [&](double cx_km, double cy_km, double cz_km, double gm_corps) {
        double rx = (cx_km * 1000.0) - x0;
        double ry = (cy_km * 1000.0) - y0;
        double rz = (cz_km * 1000.0) - z0;
        double distCorps = std::sqrt(rx * rx + ry * ry + rz * rz);
        if (distCorps < 1.0) return;

        // Vecteur unitaire pointant vers le corps
        double dx = rx / distCorps, dy = ry / distCorps, dz = rz / distCorps;
        double d_geocentrique = std::sqrt(cx_km * cx_km + cy_km * cy_km + cz_km * cz_km) * 1000.0;

        // Facteur d'échelle de marée (rapport des masses et distance au cube)
        double ratio = (gm_corps / GM_earth) * std::pow(r0 / d_geocentrique, 3);
        double cosPsi = dx * ux + dy * uy + dz * uz; // Produit scalaire zénith-corps

        // Potentiel de marée de degré 2
        double P2 = 3.0 * (cosPsi * cosPsi) - 1.0;
        double P2_prime = 3.0 * cosPsi;

        // Déplacement radial (Dr) et horizontal (Dh)
        double dr = r0 * ratio * (h2 * 0.5 * P2 + (h2 - 2.0 * l2) * cosPsi);
        double dh = r0 * ratio * l2 * P2_prime;

        // Application des incréments sur les coordonnées ECEF de la station
        *xObsM += dr * ux + dh * (dx - cosPsi * ux);
        *yObsM += dr * uy + dh * (dy - cosPsi * uy);
        *zObsM += dr * uz + dh * (dz - cosPsi * uz);
    };

    // Application cumulative de l'attraction de la Lune et du Soleil
    calculerDeplacementTidal(moonX_km, moonY_km, moonZ_km, GM_moon);
    calculerDeplacementTidal(sunX_km, sunY_km, sunZ_km, GM_sun);
}
// Calcul du retard Shapiro (en secondes) pour un corps observé depuis la Terre
double calculerRetardShapiro(double r1_km, double r2_km, double distanceObsSource_km) {
    const double G = 6.67430e-11;
    const double M_sun = 1.98847e-30;
    const double c = 299792458.0;
    
    // Conversion des distances en mètres
    double r1 = r1_km * 1000.0;
    double r2 = r2_km * 1000.0;
    double R  = distanceObsSource_km * 1000.0;
    
    // Paramètre PPN gamma = 1 (Relativité Générale)
    double facteur = (2.0 * G * M_sun) / (c * c * c);
    
    // Protection contre les divisions par zéro ou valeurs négatives dans le log
    double numerateur = r1 + r2 + R;
    double denominateur = r1 + r2 - R;
    
    if (denominateur <= 0.0) return 0.0; // Sécurité géométrique
    
    double deltaT = facteur * std::log(numerateur / denominateur);
    return deltaT; // Temps de retard en secondes
}

EMSCRIPTEN_KEEPALIVE
void evaluerOccultationsEtEclipses(AstroResult* resultsArray, int32_t count, int32_t idxSoleil, int32_t idxLune) {
    if (!resultsArray || count <= 0) return;
    AstroResult* soleil = (idxSoleil >= 0 && idxSoleil < count) ? &resultsArray[idxSoleil] : nullptr;
    AstroResult* lune   = (idxLune >= 0 && idxLune < count)     ? &resultsArray[idxLune]   : nullptr;

    if (soleil && lune) {
        double sepSolLuneArcsec = separationAngulaireArcsec(soleil->raDeg, soleil->decDeg, lune->raDeg, lune->decDeg);
        double rSolArcsec = soleil->angularDiamArcsec * 0.5;
        double rLuneArcsec = lune->angularDiamArcsec * 0.5;

        if (sepSolLuneArcsec < (rSolArcsec + rLuneArcsec)) {
            double frac = calculerFractionRecouvrementDisques(sepSolLuneArcsec, rSolArcsec, rLuneArcsec);
            soleil->occultationPct = frac * 100.0;
            soleil->occultationCode = 1;
            soleil->irradiance *= (1.0 - frac);
        }
    }
}
}
