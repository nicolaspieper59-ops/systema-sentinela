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
#define UA_EN_KM 149597870.7
#define C_KM_S 299792.458
#define RAYON_TERRE_KM 6378.137

struct EGMCoeff {
    int n;
    int m;
    double cbar;
    double sbar;
};

struct alignas(8) AstroInputParams {
    double xICRF_km, yICRF_km, zICRF_km;          // 0..23
    double vx_km_s, vy_km_s, vz_km_s;             // 24..47
    double earthVx_km_s, earthVy_km_s, earthVz_km_s; // 48..71
    double latDeg, lonDeg, altM;                  // 72..95
    double eraRad, xpSec, ypSec;                  // 96..119
    double tempC, presHpa, humiditePct, extinctionCoeff, magBruteAstre; // 120..159
    int32_t corpsType;                            // 160..163
    int32_t padding;                              // 164..167
    double dSunAstroUA, dSunEarthUA, rayonAstreKm; // 168..191
    double periodDays, eccentricity, obliquityDeg, sunLongDeg; // 192..223
    double sunX_km, sunY_km, sunZ_km;             // 224..247
    double moonX_km, moonY_km, moonZ_km;          // 248..271
    double timestampSec, deltaTSeconds;           // 272..287  -> total = 288 octets
};

struct alignas(8) AstroResult {
    double azim;                    // +0  (288)
    double elevGeom;                // +8  (296)
    double elevRefractee;           // +16 (304)
    double raDeg;                   // +24 (312)
    double decDeg;                  // +32 (320)
    double distUA;                  // +40 (328)
    double leverUT;                 // +48 (336)
    double coucherUT;               // +56 (344)
    double airMass;                 // +64 (352)
    double irradiance;              // +72 (360)
    double deltaT;                  // +80 (368)
    double ghaDeg;                  // +88 (376)
    double jde;                     // +96 (384)
    double magnitudeApparente;      // +104 (392)
    double shadowLength;            // +112 (400)
    double moonPhasePct;            // +120 (408)
    double astreAgeDays;            // +128 (416)
    double crepusculeUT;            // +136 (424)
    double dureeVisibiliteHeures;   // +144 (432)
    double angularDiamArcsec;       // +152 (440)
    double surfaceBrightness;       // +160 (448)
    double illuminatedFraction;     // +168 (456)
    double radialVelocityKmS;       // +176 (464)
    double occultationPct;          // +184 (472)
    double skyGlowMagArcsec2;       // +192 (480)
    double astreMeanTimeHours;      // +200 (488)
    double astreTrueTimeHours;      // +208 (496)
    double astreEqTempsMin;         // +216 (504)
    int32_t visibiliteCode;         // +224 (512)
    int32_t occultationCode;        // +228 (516)
    int32_t glowTypeCode;           // +232 (520)
    int32_t padding;                // +236 (524) -> total = 240 octets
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
size_t tailleAstroInputParams() { return sizeof(AstroInputParams); }

EMSCRIPTEN_KEEPALIVE
size_t tailleAstroResult() { return sizeof(AstroResult); }

EMSCRIPTEN_KEEPALIVE
void chargerCoefficientsEGM(int* n_arr, int* m_arr, double* c_arr, double* s_arr, int count) {
    g_egm_coeffs.clear();
    if (!n_arr || !m_arr || !c_arr || !s_arr || count <= 0) {
        g_egm_loaded = false;
        return;
    }
    g_egm_coeffs.reserve(count);
    for (int i = 0; i < count; ++i) {
        g_egm_coeffs.push_back({n_arr[i], m_arr[i], c_arr[i], s_arr[i]});
    }
    g_egm_loaded = true;
}

EMSCRIPTEN_KEEPALIVE
double calculerOndulationGeoideEGM(double latDeg, double lonDeg) {
    if (!std::isfinite(latDeg) || !std::isfinite(lonDeg)) return NAN;
    if (!g_egm_loaded || g_egm_coeffs.empty()) {
        // Modèle analytique de référence bas ordre (sans prétention EGM2008 complet tant que .gfc non chargé)
        double phi = latDeg * DEG2RAD;
        double lam = lonDeg * DEG2RAD;
        return 18.5 * std::sin(2.0 * phi) * std::cos(lam - 0.25);
    }
    // Somme zonale/sectorielle normalisée des coefficients chargés (degré >= 2)
    double phi = latDeg * DEG2RAD;
    double lam = lonDeg * DEG2RAD;
    double sinPhi = std::sin(phi);
    double cosPhi = std::cos(phi);
    double somme = 0.0;
    for (const auto& c : g_egm_coeffs) {
        if (c.n < 2) continue;
        double leg = (c.m == 0) ? 0.5 * (3.0 * sinPhi * sinPhi - 1.0)
                               : 3.0 * sinPhi * cosPhi;
        somme += leg * (c.cbar * std::cos(c.m * lam) + c.sbar * std::sin(c.m * lam));
    }
    return RAYON_TERRE_KM * 1000.0 * somme;
}

EMSCRIPTEN_KEEPALIVE
void calculerParametresSiderauxEtSolaires(double timestampUtcSec, double lonDeg, double deltaTSeconds, double* out4) {
    if (!out4 || !std::isfinite(timestampUtcSec) || !std::isfinite(lonDeg)) return;
    double jdUtc = 2440587.5 + timestampUtcSec / 86400.0;
    double jdTt = jdUtc + (std::isfinite(deltaTSeconds) ? deltaTSeconds : 69.184) / 86400.0;

    // Angle de rotation de la Terre (ERA) et GMST/GAST via SOFA
    double era = iauEra00(jdUtc, 0.0);
    double gmst = iauGmst06(jdUtc, 0.0, jdTt, 0.0);
    double gastRad = iauAnp(gmst + iauEe06a(jdUtc, 0.0));

    // Obliquité moyenne et longitude moyenne solaire approchée (Meeus / SOFA)
    double T = (jdTt - 2451545.0) / 36525.0;
    double epsRad = iauObl06(jdTt, 0.0);
    double L0 = std::fmod(280.46646 + 36000.76983 * T + 0.0003032 * T * T, 360.0);
    if (L0 < 0.0) L0 += 360.0;
    double M = std::fmod(357.52911 + 35999.05029 * T - 0.0001537 * T * T, 360.0) * DEG2RAD;
    double eqCenterDeg = (1.914602 - 0.004817 * T - 0.000014 * T * T) * std::sin(M)
                       + (0.019993 - 0.000101 * T) * std::sin(2.0 * M)
                       + 0.000289 * std::sin(3.0 * M);
    double sunTrueLongDeg = std::fmod(L0 + eqCenterDeg, 360.0);
    if (sunTrueLongDeg < 0.0) sunTrueLongDeg += 360.0;

    double y = std::tan(epsRad * 0.5);
    y *= y;
    double eqTempsRad = y * std::sin(2.0 * L0 * DEG2RAD)
                      - 2.0 * 0.016708634 * std::sin(M)
                      + 4.0 * 0.016708634 * y * std::sin(M) * std::cos(2.0 * L0 * DEG2RAD)
                      - 0.5 * y * y * std::sin(4.0 * L0 * DEG2RAD)
                      - 1.25 * 0.016708634 * 0.016708634 * std::sin(2.0 * M);
    double eqTempsMin = (eqTempsRad * RAD2DEG) * 4.0;

    (void)era;
    out4[0] = eqTempsMin;
    out4[1] = epsRad * RAD2DEG;
    out4[2] = sunTrueLongDeg;
    out4[3] = gastRad * RAD2DEG;
}

EMSCRIPTEN_KEEPALIVE
void calculerDepuisECEFStructure(const AstroInputParams* params, AstroResult* result) {
    if (!params || !result) return;
    std::memset(result, 0, sizeof(AstroResult));
    result->leverUT = -1.0;
    result->coucherUT = -1.0;
    result->crepusculeUT = -1.0;

    if (!std::isfinite(params->xICRF_km) || !std::isfinite(params->yICRF_km) || !std::isfinite(params->zICRF_km)) {
        result->visibiliteCode = 0;
        return;
    }

    double distKm = std::hypot(params->xICRF_km, std::hypot(params->yICRF_km, params->zICRF_km));
    if (distKm < 1e-6) {
        result->visibiliteCode = 0;
        return;
    }

    double distAU = distKm / UA_EN_KM;
    double pnat[3] = { params->xICRF_km / UA_EN_KM, params->yICRF_km / UA_EN_KM, params->zICRF_km / UA_EN_KM };
    double pld[3] = { pnat[0], pnat[1], pnat[2] };

    // Déflexion gravitationnelle solaire via SOFA iauLd (hors Soleil lui-même)
    double sunDistKm = std::hypot(params->sunX_km, std::hypot(params->sunY_km, params->sunZ_km));
    if (params->corpsType != 1 && sunDistKm > 1e3) {
        double pDir[3], sDir[3], eVec[3], pDefl[3];
        iauPn(pnat, &distAU, pDir);
        double sunDistAU = sunDistKm / UA_EN_KM;
        double sVec[3] = { params->sunX_km / UA_EN_KM, params->sunY_km / UA_EN_KM, params->sunZ_km / UA_EN_KM };
        iauPn(sVec, &sunDistAU, sDir);
        eVec[0] = -sDir[0];
        eVec[1] = -sDir[1];
        eVec[2] = -sDir[2];
        // Em = 1.0 (masse solaire en masses solaires), b lim = 1e-6 rad
        iauLd(1.0, pnat, pDir, eVec, sunDistAU, 1e-6, pld);
    }

    // Position topocentrique : soustraction du vecteur observateur sur l'ellipsoïde WGS84 (en UA)
    double a = 6378.137;
    double f = 1.0 / 298.257223563;
    double e2 = f * (2.0 - f);
    double phi = params->latDeg * DEG2RAD;
    double lam = params->lonDeg * DEG2RAD;
    double hKm = params->altM / 1000.0;
    double sinPhi = std::sin(phi);
    double cosPhi = std::cos(phi);
    double N = a / std::sqrt(1.0 - e2 * sinPhi * sinPhi);

    // Angle sidéral local approximé depuis eraRad + lonDeg (ou GAST)
    double lstRad = params->eraRad + lam;
    double cosLst = std::cos(lstRad);
    double sinLst = std::sin(lstRad);

    double xObsKm = (N + hKm) * cosPhi * cosLst;
    double yObsKm = (N + hKm) * cosPhi * sinLst;
    double zObsKm = (N * (1.0 - e2) + hKm) * sinPhi;

    double pTopo[3] = {
        pld[0] - xObsKm / UA_EN_KM,
        pld[1] - yObsKm / UA_EN_KM,
        pld[2] - zObsKm / UA_EN_KM
    };

    double topoDistAU = 0.0;
    double uTopo[3];
    iauPn(pTopo, &topoDistAU, uTopo);

    double raRad = 0.0, decRad = 0.0;
    iauC2s(uTopo, &raRad, &decRad);

    // Angle horaire local : H = LST - alpha
    double haRad = iauAnpm(lstRad - raRad);
    double azRad = 0.0, elGeomRad = 0.0;
    iauHd2ae(haRad, decRad, phi, &azRad, &elGeomRad);

    // Réfraction atmosphérique (Saemundsson / Bennett standard si P > 0 et T > -273.15)
    double elRefrRad = elGeomRad;
    double pres = std::isfinite(params->presHpa) ? params->presHpa : 1013.25;
    double temp = std::isfinite(params->tempC) ? params->tempC : 15.0;
    double elGeomDeg = elGeomRad * RAD2DEG;
    if (pres > 0.0 && (temp + 273.15) > 1.0 && elGeomDeg > -1.0) {
        double rArcmin = 1.02 / std::tan((elGeomDeg + 10.3 / (elGeomDeg + 5.11)) * DEG2RAD);
        double corrFactor = (pres / 1010.0) * (283.0 / (273.0 + temp));
        elRefrRad += (rArcmin * corrFactor / 60.0) * DEG2RAD;
    }

    // Vitesse radiale relative à l'observateur (km/s)
    double relVx = params->vx_km_s - params->earthVx_km_s;
    double relVy = params->vy_km_s - params->earthVy_km_s;
    double relVz = params->vz_km_s - params->earthVz_km_s;
    double radVel = (relVx * uTopo[0] + relVy * uTopo[1] + relVz * uTopo[2]);

    // Diamètre angulaire réel (″) si rayon > 0
    double angDiamArcsec = 0.0;
    if (params->rayonAstreKm > 0.0 && topoDistAU > 0.0) {
        double sinAng = params->rayonAstreKm / (topoDistAU * UA_EN_KM);
        angDiamArcsec = (sinAng < 1.0 ? 2.0 * std::asin(sinAng) : M_PI) * RAD2DEG * 3600.0;
    }

    // Masse d'air (Kasten & Young 1989)
    double elRefrDeg = elRefrRad * RAD2DEG;
    double airMass = 0.0;
    if (elRefrDeg > 0.0) {
        double zdDeg = 90.0 - elRefrDeg;
        airMass = 1.0 / (std::cos(zdDeg * DEG2RAD) + 0.50572 * std::pow(96.07995 - zdDeg, -1.6364));
    }

    result->azim = iauAnp(azRad) * RAD2DEG;
    result->elevGeom = elGeomDeg;
    result->elevRefractee = elRefrDeg;
    result->raDeg = iauAnp(raRad) * RAD2DEG;
    result->decDeg = decRad * RAD2DEG;
    result->distUA = topoDistAU;
    result->airMass = airMass;
    result->deltaT = params->deltaTSeconds;
    result->jde = 2440587.5 + (params->timestampSec + params->deltaTSeconds) / 86400.0;
    result->angularDiamArcsec = angDiamArcsec;
    result->radialVelocityKmS = radVel;
    result->visibiliteCode = (elRefrDeg >= 0.0) ? 1 : 0;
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
    (void)sensorSigmaArcsec;
    calculerDepuisECEFStructure(&(ctx->input), &(ctx->output));
}

} // extern "C"
