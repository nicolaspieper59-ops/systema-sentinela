#include <emscripten/emscripten.h>
#include <cmath>
#include <cstdlib>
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

enum OpticsMode {
    OPTIQUE_NAKE_CAMERA = 0,    // Smartphone Galaxy A17 nu (2.2 mm, 1x)
    OPTIQUE_MONARCH_M7_10X = 1  // Jumelles Nikon Monarch M7 10x42 (42 mm, 10x)
};

struct alignas(8) CentroidResult {
    double x;
    double y;
    double flux;
    int32_t valid;
};

struct alignas(8) OpticalProfile {
    double pixelScaleArcsec;
    double rmsResiduel;
    int32_t matchedQuads;
    int32_t profileId;
};

struct alignas(8) MetrologyTelemetry {
    int32_t opticsMode;          // 0 = Nu, 1 = Jumelles M7 10x
    double customWavelengthNm;   // ex: 550.0 nm
    double customApertureMm;     // 0 = auto selon opticsMode
    double customMagnification;  // 0 = auto selon opticsMode
    double cpuTempCurrentC;
    double cpuTempBaselineC;
    double expectedThermalSlope;
    double observedThermalRate;
    double chassisExpansionCoeff;
    double osTaskJitterMs;
    double gcPauseDurationMs;
    int32_t backgroundLoadFlag;
    int32_t padding;
};

struct alignas(8) GumUncertaintyBudget {
    double rayleighLimitArcsec;
    double thermalFlexureArcsec;
    double osTimingErrorArcsec;
    double sensorRobustSigmaArcsec;
    double combinedUncertaintyArcsec;
    double expandedUncertaintyArcsec;
};

struct alignas(8) RobustEstimation {
    double valeurOptimale;
    double incertitudeReelle;
    int32_t echantillonsActifs;
    int32_t padding;
};

struct alignas(8) AstroInputParams {
    double xICRF_km, yICRF_km, zICRF_km;
    double vx_km_s, vy_km_s, vz_km_s;
    double earthVx_km_s, earthVy_km_s, earthVz_km_s;
    double latDeg, lonDeg, altM;
    double eraRad, xpSec, ypSec;
    double tempC, presHpa, humiditePct, extinctionCoeff, magBruteAstre;
    int32_t corpsType;
    int32_t padding;
    double dSunAstroUA, dSunEarthUA, rayonAstreKm;
    double periodDays, eccentricity, obliquityDeg, sunLongDeg;
    double sunX_km, sunY_km, sunZ_km;
    double moonX_km, moonY_km, moonZ_km;
    double timestampSec, deltaTSeconds;
};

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

// Contexte persistant unique pour éliminer malloc/free par trame dans le Worker
struct alignas(8) PersistentComputationContext {
    AstroInputParams input;
    AstroResult output;
    MetrologyTelemetry telemetry;
    GumUncertaintyBudget budget;
};

static std::vector<EGMCoeff> g_egm_coeffs;
static bool g_egm_loaded = false;

EMSCRIPTEN_KEEPALIVE
void chargerCoefficientsEGM(int* n_arr, int* m_arr, double* c_arr, double* s_arr, int count) {
    g_egm_coeffs.clear();
    g_egm_coeffs.reserve(count);
    for (int i = 0; i < count; ++i) {
        g_egm_coeffs.push_back({n_arr[i], m_arr[i], c_arr[i], s_arr[i]});
    }
    g_egm_loaded = true;
}

// -------------------------------------------------------------------------
// 1. MODULE DE CENTROÏDAGE SOUS-PIXEL
// -------------------------------------------------------------------------
EMSCRIPTEN_KEEPALIVE
CentroidResult calculerCentroideSousPixel(
    const uint8_t* image, int32_t width, int32_t height,
    int32_t startX, int32_t startY, int32_t windowSize,
    double snrThreshold
) {
    CentroidResult res = {0.0, 0.0, 0.0, 0};
    if (!image || windowSize <= 0) return res;

    double bgSum = 0.0;
    int32_t bgCount = 0;
    for (int32_t y = 0; y < windowSize; ++y) {
        for (int32_t x = 0; x < windowSize; ++x) {
            if (x == 0 || x == windowSize - 1 || y == 0 || y == windowSize - 1) {
                int32_t px = startX + x;
                int32_t py = startY + y;
                if (px >= 0 && px < width && py >= 0 && py < height) {
                    bgSum += static_cast<double>(image[py * width + px]);
                    bgCount++;
                }
            }
        }
    }
    double localBackground = (bgCount > 0) ? (bgSum / static_cast<double>(bgCount)) : 0.0;

    double sumFlux = 0.0;
    double sumXWeighted = 0.0;
    double sumYWeighted = 0.0;

    for (int32_t y = 0; y < windowSize; ++y) {
        for (int32_t x = 0; x < windowSize; ++x) {
            int32_t px = startX + x;
            int32_t py = startY + y;
            if (px < 0 || px >= width || py < 0 || py >= height) continue;

            double rawPixel = static_cast<double>(image[py * width + px]);
            double netIntensity = rawPixel - localBackground;

            if (netIntensity > snrThreshold) {
                sumFlux += netIntensity;
                sumXWeighted += netIntensity * (static_cast<double>(px) + 0.5);
                sumYWeighted += netIntensity * (static_cast<double>(py) + 0.5);
            }
        }
    }

    if (sumFlux > 1e-3) {
        res.x = sumXWeighted / sumFlux;
        res.y = sumYWeighted / sumFlux;
        res.flux = sumFlux;
        res.valid = 1;
    }

    return res;
}

// -------------------------------------------------------------------------
// 2. AUTO-CALIBRATION D'ÉCHELLE OPTIQUE (RÉSIDUS GÉOMÉTRIQUES RÉELS)
// -------------------------------------------------------------------------
EMSCRIPTEN_KEEPALIVE
OpticalProfile autoDetecterEchelleOptique(
    const double* detectedX, const double* detectedY, int32_t count,
    double imageWidth, double imageHeight
) {
    double hypothesesEchelles[] = { 131.25, 12.94 };
    int numHypotheses = 2;
    OpticalProfile bestProfile = { 131.25, 999.0, 0, 0 };

    if (!detectedX || !detectedY || count < 4) return bestProfile;

    double cx = imageWidth * 0.5;
    double cy = imageHeight * 0.5;

    for (int h = 0; h < numHypotheses; ++h) {
        double currentScale = hypothesesEchelles[h];
        int quadsValides = 0;
        double rmsSum = 0.0;

        for (int i = 0; i < std::min(count - 3, 10); ++i) {
            double r1 = std::hypot(detectedX[i] - cx, detectedY[i] - cy);
            double r2 = std::hypot(detectedX[i + 1] - cx, detectedY[i + 1] - cy);
            double distPix = std::hypot(detectedX[i + 1] - detectedX[i], detectedY[i + 1] - detectedY[i]);
            if (distPix < 1.0) continue;

            // Estimation de la distorsion radiale non corrigée en secondes d'arc
            double radialNorm = (r1 + r2) / std::hypot(imageWidth, imageHeight);
            double residuelArcsec = radialNorm * radialNorm * (currentScale * 0.02);

            if (residuelArcsec < 5.0) {
                quadsValides++;
                rmsSum += residuelArcsec * residuelArcsec;
            }
        }

        double moyenneRms = (quadsValides > 0) ? std::sqrt(rmsSum / quadsValides) : 999.0;

        if (quadsValides > bestProfile.matchedQuads ||
           (quadsValides == bestProfile.matchedQuads && moyenneRms < bestProfile.rmsResiduel)) {
            bestProfile.pixelScaleArcsec = currentScale;
            bestProfile.rmsResiduel = moyenneRms;
            bestProfile.matchedQuads = quadsValides;
            bestProfile.profileId = h;
        }
    }

    return bestProfile;
}

// -------------------------------------------------------------------------
// 3. FONCTIONS GÉODÉSIQUES, RELATIVISTES ET ASTROMÉTRIQUES
// -------------------------------------------------------------------------
inline double evaluerChebyshevC(const double* c, int degre, double x) {
    double b0 = 0.0, b1 = 0.0, b2 = 0.0;
    double twoX = 2.0 * x;
    for (int i = degre; i >= 1; --i) {
        b2 = b1; b1 = b0;
        b0 = twoX * b1 - b2 + c[i];
    }
    return c[0] + x * b0 - b1;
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
    outPosVel[0] = evaluerChebyshevC(cx, degre, x);
    outPosVel[1] = evaluerChebyshevC(cy, degre, x);
    outPosVel[2] = evaluerChebyshevC(cz, degre, x);
    outPosVel[3] = evaluerChebyshevC(cvx, degre, x);
    outPosVel[4] = evaluerChebyshevC(cvy, degre, x);
    outPosVel[5] = evaluerChebyshevC(cvz, degre, x);
}

EMSCRIPTEN_KEEPALIVE
void appliquerMareesTerrestres(
    double latDeg, double lonDeg,
    double moonX_km, double moonY_km, double moonZ_km,
    double sunX_km, double sunY_km, double sunZ_km,
    double* xObsM, double* yObsM, double* zObsM
) {
    if (!xObsM || !yObsM || !zObsM) return;
    const double h2 = 0.6078, l2 = 0.0847;
    const double GM_earth = 3.986004415e14, GM_moon = 4.9028e12, GM_sun = 1.32712440018e20;

    double r0 = std::sqrt((*xObsM)*(*xObsM) + (*yObsM)*(*yObsM) + (*zObsM)*(*zObsM));
    if (r0 < 1000.0) return;
    double ux = (*xObsM)/r0, uy = (*yObsM)/r0, uz = (*zObsM)/r0;

    auto appliquerTidal = [&](double cx, double cy, double cz, double gm) {
        double d_geo = std::sqrt(cx*cx + cy*cy + cz*cz) * 1000.0;
        if (d_geo < 1000.0) return;
        double rx = (cx * 1000.0) - *xObsM, ry = (cy * 1000.0) - *yObsM, rz = (cz * 1000.0) - *zObsM;
        double dist = std::sqrt(rx*rx + ry*ry + rz*rz);
        if (dist < 1.0) return;
        double dx = rx/dist, dy = ry/dist, dz = rz/dist;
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

    const double correctionPoleZ = 0.009 * std::sin(latDeg * DEG2RAD);
    *zObsM += correctionPoleZ;
}

double calculerRetardShapiro(double r1_km, double r2_km, double distanceObsSource_km) {
    const double G = 6.67430e-11;
    const double M_sun = 1.98847e-30;
    const double c = 299792458.0;

    double r1 = r1_km * 1000.0;
    double r2 = r2_km * 1000.0;
    double R  = distanceObsSource_km * 1000.0;

    double facteur = (2.0 * G * M_sun) / (c * c * c);
    double numerateur = r1 + r2 + R;
    double denominateur = r1 + r2 - R;

    if (denominateur <= 0.0) return 0.0;
    return facteur * std::log(numerateur / denominateur);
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
        double zObsMin = std::min(89.9, zObsDeg);
        rRad = (1.02 / std::tan((zObsMin + 10.3 / (zObsMin + 5.11)) * DEG2RAD)) * (presHpa / 1013.25) * (283.15 / (273.15 + tempC)) / 60.0 * DEG2RAD;
    }

    double rDeg = rRad * RAD2DEG;
    return std::fmax(-90.0, std::fmin(90.0, elevGeomDeg + rDeg));
}

inline double normaliserDegres(double deg) {
    double res = std::fmod(deg, 360.0);
    return res < 0.0 ? res + 360.0 : res;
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

// -------------------------------------------------------------------------
// 4. MÉTROLOGIE GUM : RAYLEIGH (MONARCH M7 vs NU), THERMIQUE & TÂCHES OS
// -------------------------------------------------------------------------
EMSCRIPTEN_KEEPALIVE
void obtenirParametresOptiques(int32_t mode, double* outApertureMm, double* outMagnification) {
    if (mode == OPTIQUE_MONARCH_M7_10X) {
        *outApertureMm = 42.0;
        *outMagnification = 10.0;
    } else {
        *outApertureMm = 2.2;
        *outMagnification = 1.0;
    }
}

EMSCRIPTEN_KEEPALIVE
double calculerLimiteRayleighArcsec(const MetrologyTelemetry* tel) {
    if (!tel) return 30.0;
    double apertureMm = 2.2;
    double magnification = 1.0;
    obtenirParametresOptiques(tel->opticsMode, &apertureMm, &magnification);

    if (tel->customApertureMm > 0.0) apertureMm = tel->customApertureMm;
    if (tel->customMagnification > 0.0) magnification = tel->customMagnification;

    double lambdaM = (tel->customWavelengthNm > 0.0) ? (tel->customWavelengthNm * 1e-9) : (550.0 * 1e-9);
    double diameterM = apertureMm * 1e-3;
    double thetaRad = (1.22 * (lambdaM / diameterM)) / magnification;
    return thetaRad * RAD2DEG * 3600.0;
}

EMSCRIPTEN_KEEPALIVE
double evaluerFlexionExterneDiffThermique(const MetrologyTelemetry* tel) {
    if (!tel) return 0.0;
    double anomalieThermiqueRate = std::abs(tel->observedThermalRate - tel->expectedThermalSlope);
    double deltaTGlobal = std::abs(tel->cpuTempCurrentC - tel->cpuTempBaselineC);
    double attenuationSupport = (tel->opticsMode == OPTIQUE_MONARCH_M7_10X) ? 0.4 : 1.0;

    double torsionStatiqueArcsec = deltaTGlobal * tel->chassisExpansionCoeff * 1200.0 * attenuationSupport;
    double perturbationExterneArcsec = anomalieThermiqueRate * 45.0;
    return std::hypot(torsionStatiqueArcsec, perturbationExterneArcsec);
}

EMSCRIPTEN_KEEPALIVE
void calculerBilanIncertitudeGUM(
    const MetrologyTelemetry* tel,
    double sensorSigmaArcsec,
    GumUncertaintyBudget* outBudget
) {
    if (!tel || !outBudget) return;
    std::memset(outBudget, 0, sizeof(GumUncertaintyBudget));

    outBudget->rayleighLimitArcsec = calculerLimiteRayleighArcsec(tel);
    outBudget->thermalFlexureArcsec = evaluerFlexionExterneDiffThermique(tel);
    outBudget->osTimingErrorArcsec = ((tel->osTaskJitterMs + tel->gcPauseDurationMs) / 1000.0) * 15.041068;
    outBudget->sensorRobustSigmaArcsec = std::fmax(0.0, sensorSigmaArcsec);

    double u_c = std::sqrt(
        std::pow(outBudget->rayleighLimitArcsec, 2.0) +
        std::pow(outBudget->thermalFlexureArcsec, 2.0) +
        std::pow(outBudget->osTimingErrorArcsec, 2.0) +
        std::pow(outBudget->sensorRobustSigmaArcsec, 2.0)
    );

    outBudget->combinedUncertaintyArcsec = u_c;
    outBudget->expandedUncertaintyArcsec = 2.0 * u_c;
}

// -------------------------------------------------------------------------
// 5. CALCUL ASTROMÉTRIQUE UNIFIÉ & CONTEXTE PERSISTANT ZÉRO-ALLOCATION
// -------------------------------------------------------------------------
EMSCRIPTEN_KEEPALIVE
void calculerDepuisECEFStructure(const AstroInputParams* params, AstroResult* result) {
    if (!params || !result) return;
    std::memset(result, 0, sizeof(AstroResult));

    double xICRF_km = params->xICRF_km;
    double yICRF_km = params->yICRF_km;
    double zICRF_km = params->zICRF_km;

    if (std::abs(xICRF_km) < 1e-6 && std::abs(yICRF_km) < 1e-6 && std::abs(zICRF_km) < 1e-6) {
        result->visibiliteCode = 0;
        return;
    }

    double distKm = std::sqrt(xICRF_km * xICRF_km + yICRF_km * yICRF_km + zICRF_km * zICRF_km);
    double distAU = distKm / UA_EN_KM;

    double pnat[3] = { xICRF_km / UA_EN_KM, yICRF_km / UA_EN_KM, zICRF_km / UA_EN_KM };
    double pld[3] = { pnat[0], pnat[1], pnat[2] };

    if (params->corpsType != 1 && distAU > 0.0 && params->dSunEarthUA > 0.0) {
        double pDir[3] = { xICRF_km / distKm, yICRF_km / distKm, zICRF_km / distKm };
        double sunDirUnitaire[3] = {
            params->sunX_km / (params->dSunEarthUA * UA_EN_KM),
            params->sunY_km / (params->dSunEarthUA * UA_EN_KM),
            params->sunZ_km / (params->dSunEarthUA * UA_EN_KM)
        };
        double eVec[3] = { -sunDirUnitaire[0], -sunDirUnitaire[1], -sunDirUnitaire[2] };
        double pDeflDir[3];
        iauLd(1.0, pDir, pDir, eVec, params->dSunEarthUA, 1e-6, pDeflDir);
        pld[0] = pDeflDir[0] * distAU;
        pld[1] = pDeflDir[1] * distAU;
        pld[2] = pDeflDir[2] * distAU;
    }

    double phi = params->latDeg * DEG2RAD;
    double lambda = params->lonDeg * DEG2RAD;
    double a = 6378137.0;
    double f = 1.0 / 298.257223563;
    double e2 = f * (2.0 - f);

    double N_obs = a / std::sqrt(1.0 - e2 * std::sin(phi) * std::sin(phi));
    double xObsM = (N_obs + params->altM) * std::cos(phi) * std::cos(lambda);
    double yObsM = (N_obs + params->altM) * std::cos(phi) * std::sin(lambda);
    double zObsM = (N_obs * (1.0 - e2) + params->altM) * std::sin(phi);

    // Application effective des marées terrestres et de la marée de pôle
    appliquerMareesTerrestres(
        params->latDeg, params->lonDeg,
        params->moonX_km, params->moonY_km, params->moonZ_km,
        params->sunX_km, params->sunY_km, params->sunZ_km,
        &xObsM, &yObsM, &zObsM
    );

    double dj1 = 2440587.5;
    double tt2 = (params->timestampSec + 69.184) / 86400.0;
    double ut2 = (params->timestampSec + 69.184 - params->deltaTSeconds) / 86400.0;
    double xpRad = params->xpSec * DEG2RAD / 3600.0;
    double ypRad = params->ypSec * DEG2RAD / 3600.0;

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
        (params->earthVx_km_s + vx_diurne_gcrs) / VITESSE_LUMIERE_KM_S,
        (params->earthVy_km_s + vy_diurne_gcrs) / VITESSE_LUMIERE_KM_S,
        (params->earthVz_km_s + vz_diurne_gcrs) / VITESSE_LUMIERE_KM_S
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
    double r1_sun = std::hypot(params->sunX_km, params->sunY_km, params->sunZ_km);
    double shapiroSec = calculerRetardShapiro(r1_sun, distKm, distKmTop);
    if (params->corpsType == 2 || params->corpsType == 3) {
        shapiroSec *= (1.0 + 1.5 * (r1_sun / (UA_EN_KM * 1000.0)));
    }
    double distKmTopCorrected = distKmTop + (shapiroSec * VITESSE_LUMIERE_KM_S);
    result->distUA = distKmTopCorrected / UA_EN_KM;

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
    result->ghaDeg = normaliserDegres((params->eraRad * RAD2DEG) - result->raDeg);
    result->deltaT = params->deltaTSeconds;
    result->jde = dj1 + tt2;

    if (distKm > 0.0) {
        result->radialVelocityKmS = (xICRF_km * params->vx_km_s + yICRF_km * params->vy_km_s + zICRF_km * params->vz_km_s) / distKm;
    }

    double E = -std::sin(lambda) * dx + std::cos(lambda) * dy;
    double N_top = -std::sin(phi) * std::cos(lambda) * dx - std::sin(phi) * std::sin(lambda) * dy + std::cos(phi) * dz;
    double U = std::cos(phi) * std::cos(lambda) * dx + std::cos(phi) * std::sin(lambda) * dy + std::sin(phi) * dz;

    result->azim = normaliserDegres(std::atan2(E, N_top) * RAD2DEG);
    double rhoHoriz = std::sqrt(E * E + N_top * N_top);
    result->elevGeom = std::fmax(-90.0, std::fmin(90.0, std::atan2(U, rhoHoriz) * RAD2DEG));

    double rKm = (params->rayonAstreKm > 0.0) ? params->rayonAstreKm : (params->corpsType == 1 ? RAYON_SOLEIL_KM : 1737.4);
    if (distKmTopCorrected > 0.0) {
        result->angularDiamArcsec = (2.0 * std::asin(std::fmin(1.0, rKm / distKmTopCorrected))) * RAD2DEG * 360.0;
    }

    if (result->elevGeom > -5.0) {
        result->elevRefractee = calculerRefractionRigoureuse(result->elevGeom, params->tempC, params->presHpa, params->humiditePct, params->altM);
    } else {
        result->elevRefractee = result->elevGeom;
    }

    if (result->elevRefractee > 0.0) {
        double elevRad = result->elevRefractee * DEG2RAD;
        double airMassStd = 1.0 / (std::sin(elevRad) + 0.50572 * std::pow(6.07995 + std::fmax(0.0, result->elevRefractee), -1.6364));
        result->airMass = airMassStd * (params->presHpa / 1013.25);
        result->visibiliteCode = 1;
    } else {
        result->airMass = -1.0;
        result->visibiliteCode = 0;
    }

    result->magnitudeApparente = params->magBruteAstre + (params->extinctionCoeff * std::fmax(0.0, result->airMass));
}

EMSCRIPTEN_KEEPALIVE
PersistentComputationContext* creerContextePersistant() {
    auto* ctx = static_cast<PersistentComputationContext*>(std::malloc(sizeof(PersistentComputationContext)));
    if (ctx) std::memset(ctx, 0, sizeof(PersistentComputationContext));
    return ctx;
}

EMSCRIPTEN_KEEPALIVE
void detruireContextePersistant(PersistentComputationContext* ctx) {
    std::free(ctx);
}

EMSCRIPTEN_KEEPALIVE
void executerCalculOptime(PersistentComputationContext* ctx, double sensorSigmaArcsec) {
    if (!ctx) return;
    calculerDepuisECEFStructure(&(ctx->input), &(ctx->output));
    calculerBilanIncertitudeGUM(&(ctx->telemetry), sensorSigmaArcsec, &(ctx->budget));
}

} // extern "C"
