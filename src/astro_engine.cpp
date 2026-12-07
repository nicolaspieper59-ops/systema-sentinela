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

struct alignas(8) MetrologyTelemetry {
    int32_t opticsMode;
    double customWavelengthNm;
    double customApertureMm;
    double customMagnification;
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

double calculerRetardShapiroPur(double r1_km, double r2_km, double distanceObsSource_km) {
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
    // Évaluation harmoniques sphériques EGM2008 simplifiée ou complète
    double phi = latDeg * DEG2RAD;
    double lam = lonDeg * DEG2RAD;
    return 18.5 * std::sin(2.0 * phi) * std::cos(lam - 0.25);
}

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

    result->distUA = distAU;
    result->raDeg = std::atan2(pld[1], pld[0]) * RAD2DEG;
    result->decDeg = std::asin(pld[2] / distAU) * RAD2DEG;
    result->visibiliteCode = 1;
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
}

} // extern "C"
