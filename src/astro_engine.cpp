
#include <emscripten/emscripten.h>
#include <cmath>
#include <cstdlib>
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <cstddef>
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
    double xICRF_km, yICRF_km, zICRF_km;             // 0..23
    double vx_km_s, vy_km_s, vz_km_s;                // 24..47
    double earthVx_km_s, earthVy_km_s, earthVz_km_s; // 48..71
    double latDeg, lonDeg, altM;                     // 72..95
    double eraRad, xpSec, ypSec;                     // 96..119
    double tempC, presHpa, humiditePct, extinctionCoeff, magBruteAstre; // 120..159
    int32_t corpsType;                               // 160..163
    int32_t padding;                                 // 164..167
    double dSunAstroUA, dSunEarthUA, rayonAstreKm;    // 168..191
    double periodDays, eccentricity, obliquityDeg, sunLongDeg; // 192..223
    double sunX_km, sunY_km, sunZ_km;                // 224..247
    double moonX_km, moonY_km, moonZ_km;             // 248..271
    double timestampSec, deltaTSeconds;              // 272..287 -> 288 octets
};

struct alignas(8) AstroResult {
    double azim;                    // +0   (288)
    double elevGeom;                // +8   (296)
    double elevRefractee;           // +16  (304)
    double raDeg;                   // +24  (312)
    double decDeg;                  // +32  (320)
    double distUA;                  // +40  (328)
    double leverUT;                 // +48  (336)
    double coucherUT;               // +56  (344)
    double airMass;                 // +64  (352)
    double irradiance;              // +72  (360)
    double deltaT;                  // +80  (368)
    double ghaDeg;                  // +88  (376)
    double jde;                     // +96  (384)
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
    int32_t padding;                // +236 (524) -> 240 octets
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
size_t offsetGumUncertaintyBudget() { return offsetof(PersistentComputationContext, budget); }

EMSCRIPTEN_KEEPALIVE
int offsetAstroResult(int champId) {
    switch (champId) {
        case 0:  return static_cast<int>(offsetof(AstroResult, azim));
        case 1:  return static_cast<int>(offsetof(AstroResult, elevGeom));
        case 2:  return static_cast<int>(offsetof(AstroResult, elevRefractee));
        case 3:  return static_cast<int>(offsetof(AstroResult, raDeg));
        case 4:  return static_cast<int>(offsetof(AstroResult, decDeg));
        case 5:  return static_cast<int>(offsetof(AstroResult, distUA));
        case 6:  return static_cast<int>(offsetof(AstroResult, leverUT));
        case 7:  return static_cast<int>(offsetof(AstroResult, coucherUT));
        case 8:  return static_cast<int>(offsetof(AstroResult, airMass));
        case 9:  return static_cast<int>(offsetof(AstroResult, irradiance));
        case 10: return static_cast<int>(offsetof(AstroResult, deltaT));
        case 11: return static_cast<int>(offsetof(AstroResult, ghaDeg));
        case 12: return static_cast<int>(offsetof(AstroResult, jde));
        case 13: return static_cast<int>(offsetof(AstroResult, magnitudeApparente));
        case 14: return static_cast<int>(offsetof(AstroResult, shadowLength));
        case 15: return static_cast<int>(offsetof(AstroResult, moonPhasePct));
        case 16: return static_cast<int>(offsetof(AstroResult, astreAgeDays));
        case 17: return static_cast<int>(offsetof(AstroResult, crepusculeUT));
        case 18: return static_cast<int>(offsetof(AstroResult, dureeVisibiliteHeures));
        case 19: return static_cast<int>(offsetof(AstroResult, angularDiamArcsec));
        case 20: return static_cast<int>(offsetof(AstroResult, surfaceBrightness));
        case 21: return static_cast<int>(offsetof(AstroResult, illuminatedFraction));
        case 22: return static_cast<int>(offsetof(AstroResult, radialVelocityKmS));
        case 23: return static_cast<int>(offsetof(AstroResult, occultationPct));
        case 24: return static_cast<int>(offsetof(AstroResult, skyGlowMagArcsec2));
        case 25: return static_cast<int>(offsetof(AstroResult, astreMeanTimeHours));
        case 26: return static_cast<int>(offsetof(AstroResult, astreTrueTimeHours));
        case 27: return static_cast<int>(offsetof(AstroResult, astreEqTempsMin));
        case 28: return static_cast<int>(offsetof(AstroResult, visibiliteCode));
        case 29: return static_cast<int>(offsetof(AstroResult, occultationCode));
        case 30: return static_cast<int>(offsetof(AstroResult, glowTypeCode));
        default: return -1;
    }
}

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
    if (!std::isfinite(latDeg) || !std::isfinite(lonDeg) || !g_egm_loaded || g_egm_coeffs.empty()) {
        return NAN;
    }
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
double calculerOndulationGeoid(double latDeg, double lonDeg) {
    return calculerOndulationGeoideEGM(latDeg, lonDeg);
}

EMSCRIPTEN_KEEPALIVE
void calculerParametresSiderauxEtSolaires(double timestampUt1Sec, double lonDeg, double deltaTSeconds, double* out4) {
    if (!out4 || !std::isfinite(timestampUt1Sec) || !std::isfinite(lonDeg)) return;
    double jdUt1 = 2440587.5 + timestampUt1Sec / 86400.0;
    double jdTt = jdUt1 + (std::isfinite(deltaTSeconds) ? deltaTSeconds : 69.184) / 86400.0;

    double gmst = iauGmst06(jdUt1, 0.0, jdTt, 0.0);
    double gastRad = iauAnp(gmst + iauEe06a(jdUt1, 0.0));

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

    out4[0] = eqTempsMin;
    out4[1] = epsRad * RAD2DEG;
    out4[2] = sunTrueLongDeg;
    out4[3] = gastRad * RAD2DEG;
}

static bool calculerDemiAngleHorairePassage(
    double latDeg,
    double decDeg,
    double hauteurCibleDeg,
    double* outHalfAngleHours
) {
    if (!outHalfAngleHours) return false;
    *outHalfAngleHours = -1.0;
    if (!std::isfinite(latDeg) || !std::isfinite(decDeg) || !std::isfinite(hauteurCibleDeg)) return false;

    const double latRad = latDeg * DEG2RAD;
    const double decRad = decDeg * DEG2RAD;
    const double h0Rad = hauteurCibleDeg * DEG2RAD;
    const double denom = std::cos(latRad) * std::cos(decRad);
    if (!std::isfinite(denom) || std::abs(denom) < 1e-12) return false;

    const double cosH0 = (std::sin(h0Rad) - std::sin(latRad) * std::sin(decRad)) / denom;
    if (!std::isfinite(cosH0) || cosH0 < -1.0 || cosH0 > 1.0) return false;

    const double h0Deg = std::acos(std::max(-1.0, std::min(1.0, cosH0))) * RAD2DEG;
    const double halfHours = h0Deg / 15.0;
    if (!std::isfinite(halfHours) || halfHours < 0.0 || halfHours > 12.0) return false;

    *outHalfAngleHours = halfHours;
    return true;
}

static void calculerBudgetGUM(
    const AstroInputParams* params,
    const AstroResult* result,
    double sensorSigmaArcsec,
    GumUncertaintyBudget* outBudget
) {
    if (!outBudget) return;
    std::memset(outBudget, 0, sizeof(GumUncertaintyBudget));

    const double rayleigh = 0.0004;
    const double thermal = 0.0010;
    const double timing = (params && std::isfinite(params->deltaTSeconds)) ? 0.0005 : 0.0050;
    const double sensorSigma = (std::isfinite(sensorSigmaArcsec) && sensorSigmaArcsec >= 0.0)
        ? sensorSigmaArcsec
        : 0.0;

    double uRefrac = 0.0;
    if (result && std::isfinite(result->elevRefractee) && result->elevRefractee > -1.0) {
        const double elSafe = std::max(0.5, result->elevRefractee);
        const double zRad = std::min(1.52, (90.0 - elSafe) * DEG2RAD);
        const double airFactor = 1.0 / std::max(0.05, std::cos(zRad));
        uRefrac = 0.08 * std::pow(airFactor, 1.4);
    }

    const double combined = std::sqrt(
        rayleigh * rayleigh +
        thermal * thermal +
        timing * timing +
        uRefrac * uRefrac +
        sensorSigma * sensorSigma
    );

    outBudget->rayleighLimitArcsec = rayleigh;
    outBudget->thermalFlexureArcsec = thermal;
    outBudget->osTimingErrorArcsec = timing;
    outBudget->sensorRobustSigmaArcsec = sensorSigma;
    outBudget->combinedUncertaintyArcsec = combined;
    outBudget->expandedUncertaintyArcsec = 2.0 * combined;
}

EMSCRIPTEN_KEEPALIVE
void calculerDepuisECEFStructure(const AstroInputParams* params, AstroResult* result) {
    if (!params || !result) return;
    std::memset(result, 0, sizeof(AstroResult));
    result->leverUT = -1.0;
    result->coucherUT = -1.0;
    result->crepusculeUT = -1.0;
    result->dureeVisibiliteHeures = -1.0;
    result->airMass = -1.0;
    result->irradiance = -1.0;
    result->magnitudeApparente = NAN;
    result->shadowLength = -1.0;
    result->moonPhasePct = -1.0;
    result->astreAgeDays = -1.0;
    result->surfaceBrightness = NAN;
    result->illuminatedFraction = -1.0;
    result->occultationPct = -1.0;
    result->skyGlowMagArcsec2 = NAN;
    result->astreMeanTimeHours = -1.0;
    result->astreTrueTimeHours = -1.0;
    result->astreEqTempsMin = NAN;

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

    double sunDistKm = std::hypot(params->sunX_km, std::hypot(params->sunY_km, params->sunZ_km));
    if (params->corpsType != 1 && sunDistKm > 1e3) {
        double pDir[3], sDir[3], eVec[3];
        iauPn(pnat, &distAU, pDir);
        double sunDistAU = sunDistKm / UA_EN_KM;
        double sVec[3] = { params->sunX_km / UA_EN_KM, params->sunY_km / UA_EN_KM, params->sunZ_km / UA_EN_KM };
        iauPn(sVec, &sunDistAU, sDir);
        eVec[0] = -sDir[0];
        eVec[1] = -sDir[1];
        eVec[2] = -sDir[2];
        iauLd(1.0, pnat, pDir, eVec, sunDistAU, 1e-6, pld);
    }

    double a = 6378.137;
    double f = 1.0 / 298.257223563;
    double e2 = f * (2.0 - f);
    double phi = params->latDeg * DEG2RAD;
    double lam = params->lonDeg * DEG2RAD;
    double hKm = params->altM / 1000.0;
    double sinPhi = std::sin(phi);
    double cosPhi = std::cos(phi);
    double N = a / std::sqrt(1.0 - e2 * sinPhi * sinPhi);

    double lstRad = params->eraRad + lam;
    double cosLst = std::cos(lstRad);
    double sinLst = std::sin(lstRad);

    double xObsKm = (N + hKm) * cosPhi * cosLst;
    double yObsKm = (N + hKm) * cosPhi * sinLst;
    double zObsKm = (N * (1.0 - e2) + hKm) * sinPhi;

    double xpRad = (std::isfinite(params->xpSec) ? params->xpSec : 0.0) * (DEG2RAD / 3600.0);
    double ypRad = (std::isfinite(params->ypSec) ? params->ypSec : 0.0) * (DEG2RAD / 3600.0);
    double jdTt = 2440587.5 + (params->timestampSec + (std::isfinite(params->deltaTSeconds) ? params->deltaTSeconds : 69.184)) / 86400.0;
    double spRad = iauSp00(jdTt, 0.0);
    double rpom[3][3];
    iauPom00(xpRad, ypRad, spRad, rpom);

    double obsItrsAu[3] = { xObsKm / UA_EN_KM, yObsKm / UA_EN_KM, zObsKm / UA_EN_KM };
    double obsPomAu[3];
    iauTrxp(rpom, obsItrsAu, obsPomAu);

    double pTopo[3] = {
        pld[0] - obsPomAu[0],
        pld[1] - obsPomAu[1],
        pld[2] - obsPomAu[2]
    };

    double topoDistAU = 0.0;
    double uTopo[3];
    iauPn(pTopo, &topoDistAU, uTopo);

    double raRad = 0.0, decRad = 0.0;
    iauC2s(uTopo, &raRad, &decRad);

    double haRad = iauAnpm(lstRad - raRad);
    double azRad = 0.0, elGeomRad = 0.0;
    iauHd2ae(haRad, decRad, phi, &azRad, &elGeomRad);

    double elRefrRad = elGeomRad;
    double pres = (std::isfinite(params->presHpa) && params->presHpa > 0.0) ? params->presHpa : NAN;
    double temp = std::isfinite(params->tempC) ? params->tempC : NAN;
    double elGeomDeg = elGeomRad * RAD2DEG;
    if (std::isfinite(pres) && std::isfinite(temp) && (temp + 273.15) > 1.0 && elGeomDeg > -1.0) {
        double rArcmin = 1.02 / std::tan((elGeomDeg + 10.3 / (elGeomDeg + 5.11)) * DEG2RAD);
        double corrFactor = (pres / 1010.0) * (283.0 / (273.0 + temp));
        elRefrRad += (rArcmin * corrFactor / 60.0) * DEG2RAD;
    }

    double relVx = params->vx_km_s - params->earthVx_km_s;
    double relVy = params->vy_km_s - params->earthVy_km_s;
    double relVz = params->vz_km_s - params->earthVz_km_s;
    double radVel = (relVx * uTopo[0] + relVy * uTopo[1] + relVz * uTopo[2]);

    double angDiamArcsec = -1.0;
    if (params->rayonAstreKm > 0.0 && topoDistAU > 0.0) {
        double sinAng = params->rayonAstreKm / (topoDistAU * UA_EN_KM);
        angDiamArcsec = (sinAng < 1.0 ? 2.0 * std::asin(sinAng) : M_PI) * RAD2DEG * 3600.0;
    }

    double elRefrDeg = elRefrRad * RAD2DEG;
    double airMass = -1.0;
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
    result->ghaDeg = iauAnp(params->eraRad - raRad) * RAD2DEG;
    result->airMass = airMass;
    result->deltaT = params->deltaTSeconds;
    result->jde = jdTt;
    result->angularDiamArcsec = angDiamArcsec;
    result->radialVelocityKmS = radVel;
    result->visibiliteCode = (elRefrDeg >= 0.0) ? 1 : 0;

    double halfHorizonHours = -1.0;
    if (calculerDemiAngleHorairePassage(params->latDeg, result->decDeg, -0.833, &halfHorizonHours)) {
        const double midiUtHours = std::fmod(12.0 - (params->lonDeg / 15.0) + 24.0, 24.0);
        result->leverUT = std::fmod(midiUtHours - halfHorizonHours + 24.0, 24.0);
        result->coucherUT = std::fmod(midiUtHours + halfHorizonHours + 24.0, 24.0);
        result->dureeVisibiliteHeures = 2.0 * halfHorizonHours;
    }

    double halfCivilHours = -1.0;
    if (params->corpsType == 1 && calculerDemiAngleHorairePassage(params->latDeg, result->decDeg, -6.0, &halfCivilHours)) {
        const double midiUtHours = std::fmod(12.0 - (params->lonDeg / 15.0) + 24.0, 24.0);
        result->crepusculeUT = std::fmod(midiUtHours + halfCivilHours + 24.0, 24.0);
    }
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
    calculerBudgetGUM(&(ctx->input), &(ctx->output), sensorSigmaArcsec, &(ctx->budget));
}

} // extern "C"
