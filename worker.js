/**
 * SYSTEMA SENTINELA — WEB WORKER KERNEL (v19.83 - Vecteurs géocentriques alignés + lecture AstroResult complète)
 */

let jplMatrixData = null;
let wmmTableauCoeffs = null;
let egmTableauCoeffs = null;
let wasmPret = false;
let wmmPret = false;
let wasmContextPtr = null;
let iersEopCourant = { xp_arcsec: null, yp_arcsec: null, ut1_utc_sec: null };

const UA_EN_KM = 149597870.7;
const DELTA_T_DEFAUT_SEC = 69.184;

const RAYONS_CORPS_KM = {
    soleil: 696340.0, sun: 696340.0,
    lune: 1737.4, moon: 1737.4,
    mercure: 2439.7, mercury: 2439.7,
    venus: 6051.8,
    mars: 3396.2,
    jupiter: 71492.0,
    saturne: 60268.0, saturn: 60268.0,
    uranus: 25559.0,
    neptune: 24764.0
};

var Module = {
    onRuntimeInitialized: function () {
        wasmPret = true;
        if (typeof Module._creerContextePersistant === 'function') {
            wasmContextPtr = Module._creerContextePersistant();
        }
        self.postMessage({ type: 'WORKER_READY' });
    }
};

importScripts('./wasm_astronomie.js');

self.onmessage = function (e) {
    try {
        const data = e.data;
        if (!data || typeof data !== 'object') return;

        switch (data.type) {
            case 'UPDATE_JPL_MATRIX':
                if (!data.matrix || !data.matrix.DATA || typeof data.matrix.DATA !== 'object') {
                    throw new Error("Matrice JPL invalide : propriété DATA manquante.");
                }
                jplMatrixData = data.matrix;
                if (data.matrix.ALMANACH && data.matrix.ALMANACH.iers_eop) {
                    const eop = data.matrix.ALMANACH.iers_eop;
                    iersEopCourant = {
                        xp_arcsec: estNombreFini(eop.xp_arcsec) ? eop.xp_arcsec : iersEopCourant.xp_arcsec,
                        yp_arcsec: estNombreFini(eop.yp_arcsec) ? eop.yp_arcsec : iersEopCourant.yp_arcsec,
                        ut1_utc_sec: estNombreFini(eop.ut1_utc_sec) ? eop.ut1_utc_sec : iersEopCourant.ut1_utc_sec
                    };
                }
                self.postMessage({ type: 'JPL_MATRIX_UPDATED' });
                break;

            case 'UPDATE_IERS_EOP':
                if (data.eop && typeof data.eop === 'object') {
                    iersEopCourant = {
                        xp_arcsec: estNombreFini(data.eop.xp_arcsec) ? data.eop.xp_arcsec : iersEopCourant.xp_arcsec,
                        yp_arcsec: estNombreFini(data.eop.yp_arcsec) ? data.eop.yp_arcsec : iersEopCourant.yp_arcsec,
                        ut1_utc_sec: estNombreFini(data.eop.ut1_utc_sec) ? data.eop.ut1_utc_sec : iersEopCourant.ut1_utc_sec
                    };
                }
                break;

            case 'LOAD_WMM_COF_TEXT':
                if (typeof data.text !== 'string' || !data.text.trim()) {
                    throw new Error("Contenu WMM .COF vide ou invalide.");
                }
                wmmTableauCoeffs = analyserTexteWMMStricte(data.text);
                wmmPret = wmmTableauCoeffs.length > 0;
                self.postMessage({ type: 'WMM_LOADED', status: wmmPret ? 'success' : 'empty' });
                break;

            case 'LOAD_EGM_GFC_TEXT':
                if (typeof data.text !== 'string' || !data.text.trim()) {
                    throw new Error("Contenu EGM .GFC vide ou invalide.");
                }
                egmTableauCoeffs = analyserTexteEGM2008Stricte(data.text);
                if (typeof Module._chargerCoefficientsEGM === 'function' && egmTableauCoeffs) {
                    injecterCoefficientsEGMWasm(egmTableauCoeffs);
                }
                self.postMessage({ type: 'EGM_LOADED', status: 'success' });
                break;

            case 'COMPUTE':
                if (!wasmPret || !wasmContextPtr) return;
                traiterCalculsWasmStricts(data);
                break;
        }
    } catch (erreur) {
        self.postMessage({ type: 'FATAL_ERROR', message: erreur && erreur.message ? erreur.message : String(erreur) });
    }
};

function estNombreFini(val) {
    return typeof val === 'number' && Number.isFinite(val);
}

function lireDoubleFini(f64, baseDoubleIdx, offsetIdx, fallback = NaN) {
    const val = f64[baseDoubleIdx + offsetIdx];
    return estNombreFini(val) ? val : fallback;
}

function lireDoubleOuNull(f64, outDoubleIdx, champDoubleIdx, champId = -1) {
    if (champId >= 0 && typeof Module._offsetAstroResult === 'function') {
        const relByte = Number(Module._offsetAstroResult(champId));
        if (estNombreFini(relByte) && relByte >= 0) {
            const valByte = f64[((outDoubleIdx << 3) + relByte) >> 3];
            return estNombreFini(valByte) ? valByte : null;
        }
    }
    const val = f64[outDoubleIdx + champDoubleIdx];
    return estNombreFini(val) ? val : null;
}

// Dans lireOffsetsStructureWasm() de worker (12)_2.js
function lireOffsetsStructureWasm() {
    const tailleInput = (typeof Module._tailleAstroInputParams === 'function')
        ? Number(Module._tailleAstroInputParams())
        : 288;
    const tailleResult = (typeof Module._tailleAstroResult === 'function')
        ? Number(Module._tailleAstroResult())
        : 240;
    const offsetOutput = (typeof Module._offsetAstroOutput === 'function')
        ? Number(Module._offsetAstroOutput())
        : tailleInput;
    const offsetBudget = (typeof Module._offsetGumUncertaintyBudget === 'function')
        ? Number(Module._offsetGumUncertaintyBudget())
        : 608;
    return {
        offsetInput: 0,
        offsetOutput: estNombreFini(offsetOutput) && offsetOutput >= 0 ? offsetOutput : 288,
        offsetBudget: estNombreFini(offsetBudget) && offsetBudget >= 0 ? offsetBudget : 608,
        tailleInput,
        tailleResult
    };
}

function analyserTexteWMMStricte(texte) {
    const lignes = texte.split('\n');
    const coeffs = [];
    for (let ligne of lignes) {
        const lineTrim = ligne.trim();
        if (!lineTrim || lineTrim.startsWith('99999999') || lineTrim.startsWith('WMM')) continue;
        const elements = lineTrim.split(/\s+/);
        if (elements.length >= 6) {
            const n = parseInt(elements[0], 10);
            const m = parseInt(elements[1], 10);
            const gnm = parseFloat(elements[2]);
            const hnm = parseFloat(elements[3]);
            const dgnm = parseFloat(elements[4]);
            const dhnm = parseFloat(elements[5]);
            if (!isNaN(n) && !isNaN(m) && n <= 12 && estNombreFini(gnm) && estNombreFini(hnm) && estNombreFini(dgnm) && estNombreFini(dhnm)) {
                coeffs.push({ n, m, gnm, hnm, dgnm, dhnm });
            }
        }
    }
    return coeffs;
}

function calculerAnneeDecimaleUtc(timestampMs) {
    const d = new Date(timestampMs);
    const annee = d.getUTCFullYear();
    const debutAnnee = Date.UTC(annee, 0, 1, 0, 0, 0);
    const finAnnee = Date.UTC(annee + 1, 0, 1, 0, 0, 0);
    return annee + (timestampMs - debutAnnee) / (finAnnee - debutAnnee);
}

function calculerDeltaTSecondes(timestampSec, ut1UtcSec = null) {
    if (estNombreFini(ut1UtcSec)) {
        return 37.0 + 32.184 - ut1UtcSec;
    }
    if (!estNombreFini(timestampSec)) return DELTA_T_DEFAUT_SEC;
    const anneeDecimale = calculerAnneeDecimaleUtc(timestampSec * 1000.0);
    if (anneeDecimale >= 2017.0 && anneeDecimale <= 2030.0) {
        return DELTA_T_DEFAUT_SEC;
    }
    const t = anneeDecimale - 2000.0;
    return 62.92 + 0.32217 * t + 0.005589 * t * t;
}

function calculerWMM2025Complet(latDeg, lonDeg, altMeters, timestampMs, coeffs) {
    if (!Array.isArray(coeffs) || coeffs.length === 0) return null;

    const deg2rad = Math.PI / 180.0;
    const rad2deg = 180.0 / Math.PI;
    const a = 6378.137;
    const f = 1.0 / 298.257223563;
    const e2 = f * (2.0 - f);
    const r0 = 6371.2;

    const phi = latDeg * deg2rad;
    const lam = lonDeg * deg2rad;
    const hKm = altMeters / 1000.0;

    const sinPhi = Math.sin(phi);
    const cosPhi = Math.cos(phi);
    const rc = a / Math.sqrt(1.0 - e2 * sinPhi * sinPhi);

    const p = (rc + hKm) * cosPhi;
    const z = (rc * (1.0 - e2) + hKm) * sinPhi;
    const r = Math.hypot(p, z);
    const phiGc = Math.asin(Math.max(-1.0, Math.min(1.0, z / r)));
    const cosPsi = Math.cos(phi - phiGc);
    const sinPsi = Math.sin(phi - phiGc);

    const sinTheta = Math.cos(phiGc);
    const cosTheta = Math.sin(phiGc);

    const nMax = 12;
    const P = Array.from({ length: nMax + 2 }, () => new Float64Array(nMax + 2));
    const dP = Array.from({ length: nMax + 2 }, () => new Float64Array(nMax + 2));
    P[0][0] = 1.0;

    for (let n = 1; n <= nMax; n++) {
        for (let m = 0; m <= n; m++) {
            if (n === m) {
                const factor = Math.sqrt((2.0 * n - 1.0) / (2.0 * n));
                P[n][m] = factor * sinTheta * P[n - 1][m - 1];
                dP[n][m] = factor * (cosTheta * P[n - 1][m - 1] + sinTheta * dP[n - 1][m - 1]);
            } else if (n === 1 && m === 0) {
                P[1][0] = cosTheta * P[0][0];
                dP[1][0] = -sinTheta * P[0][0] + cosTheta * dP[0][0];
            } else {
                const k = ((n - 1) * (n - 1) - m * m) / ((2 * n - 1) * (2 * n - 3));
                P[n][m] = cosTheta * P[n - 1][m] - k * P[n - 2][m];
                dP[n][m] = -sinTheta * P[n - 1][m] + cosTheta * dP[n - 1][m] - k * dP[n - 2][m];
            }
        }
    }

    const S = Array.from({ length: nMax + 2 }, () => new Float64Array(nMax + 2));
    S[0][0] = 1.0;
    for (let n = 1; n <= nMax; n++) {
        S[n][0] = S[n - 1][0] * (2 * n - 1) / n;
        for (let m = 1; m <= n; m++) {
            const delta = (m === 1) ? 2.0 : 1.0;
            S[n][m] = S[n][m - 1] * Math.sqrt(delta * (n - m + 1) / (n + m));
        }
    }
    for (let n = 1; n <= nMax; n++) {
        for (let m = 0; m <= n; m++) {
            P[n][m] *= S[n][m];
            dP[n][m] *= S[n][m];
        }
    }

    const dt = calculerAnneeDecimaleUtc(timestampMs) - 2025.0;
    const cosMLam = new Float64Array(nMax + 1);
    const sinMLam = new Float64Array(nMax + 1);
    for (let m = 0; m <= nMax; m++) {
        cosMLam[m] = Math.cos(m * lam);
        sinMLam[m] = Math.sin(m * lam);
    }

    const ratioPow = new Float64Array(nMax + 3);
    const ratio = r0 / r;
    ratioPow[0] = 1.0;
    for (let k = 1; k <= nMax + 2; k++) ratioPow[k] = ratioPow[k - 1] * ratio;

    let bxGc = 0.0, byGc = 0.0, bzGc = 0.0;
    let dbxGc = 0.0, dbyGc = 0.0, dbzGc = 0.0;
    const safeSinTheta = Math.abs(sinTheta) > 1e-8 ? sinTheta : 1e-8;

    for (const c of coeffs) {
        const { n, m, gnm, hnm, dgnm, dhnm } = c;
        if (n < 1 || n > nMax || m < 0 || m > n) continue;
        const g = gnm + dt * dgnm;
        const h = hnm + dt * dhnm;
        const rp = ratioPow[n + 2];

        const termCos = g * cosMLam[m] + h * sinMLam[m];
        const dTermCos = dgnm * cosMLam[m] + dhnm * sinMLam[m];
        const termSin = m * (g * sinMLam[m] - h * cosMLam[m]);
        const dTermSin = m * (dgnm * sinMLam[m] - dhnm * cosMLam[m]);

        bxGc += rp * termCos * dP[n][m];
        byGc += rp * termSin * P[n][m] / safeSinTheta;
        bzGc -= (n + 1) * rp * termCos * P[n][m];

        dbxGc += rp * dTermCos * dP[n][m];
        dbyGc += rp * dTermSin * P[n][m] / safeSinTheta;
        dbzGc -= (n + 1) * rp * dTermCos * P[n][m];
    }

    const x = bxGc * cosPsi - bzGc * sinPsi;
    const y = byGc;
    const zGeo = bxGc * sinPsi + bzGc * cosPsi;

    const dx = dbxGc * cosPsi - dbzGc * sinPsi;
    const dy = dbyGc;
    const dzGeo = dbxGc * sinPsi + dbzGc * cosPsi;

    const H = Math.hypot(x, y);
    const F = Math.hypot(H, zGeo);
    const decRad = Math.atan2(y, x);
    const incRad = Math.atan2(zGeo, H);

    const dF = F > 1e-6 ? (x * dx + y * dy + zGeo * dzGeo) / F : 0.0;
    const dDecRad = H > 1e-6 ? (x * dy - y * dx) / (H * H) : 0.0;

    return {
        declination: decRad * rad2deg,
        inclination: incRad * rad2deg,
        totalIntensity: F,
        horizontalIntensity: H,
        secularVariationNt: dF,
        secularDeclinationMin: dDecRad * rad2deg * 60.0
    };
}

function analyserTexteEGM2008Stricte(texte) {
    const lignes = texte.split('\n');
    const nArr = [], mArr = [], cArr = [], sArr = [];
    for (let ligne of lignes) {
        const lineTrim = ligne.trim();
        if (!lineTrim || lineTrim.startsWith('#')) continue;
        const elements = lineTrim.split(/\s+/);
        if (elements.length >= 5 && elements[0] === 'gfc') {
            const n = parseInt(elements[1], 10);
            const m = parseInt(elements[2], 10);
            const c = parseFloat(elements[3]);
            const s = parseFloat(elements[4]);
            if (!isNaN(n) && !isNaN(m) && n <= 180 && estNombreFini(c) && estNombreFini(s)) {
                nArr.push(n);
                mArr.push(m);
                cArr.push(c);
                sArr.push(s);
            }
        }
    }
    return { nArr, mArr, cArr, sArr };
}

function injecterCoefficientsEGMWasm(egm) {
    const count = egm.nArr.length;
    if (!count) return;
    const nPtr = Module._malloc(count * 4);
    const mPtr = Module._malloc(count * 4);
    const cPtr = Module._malloc(count * 8);
    const sPtr = Module._malloc(count * 8);

    try {
        Module.HEAP32.set(new Int32Array(egm.nArr), nPtr >> 2);
        Module.HEAP32.set(new Int32Array(egm.mArr), mPtr >> 2);
        Module.HEAPF64.set(new Float64Array(egm.cArr), cPtr >> 3);
        Module.HEAPF64.set(new Float64Array(egm.sArr), sPtr >> 3);
        Module._chargerCoefficientsEGM(nPtr, mPtr, cPtr, sPtr, count);
    } finally {
        Module._free(nPtr);
        Module._free(mPtr);
        Module._free(cPtr);
        Module._free(sPtr);
    }
}

function validerEntreesCalcul(params) {
    if (!params || !estNombreFini(params.timestampUtc)) {
        throw new Error("Timestamp UTC invalide ou non fini.");
    }
    const c = params.coords;
    if (!c || !estNombreFini(c.lat) || !estNombreFini(c.lon) || !estNombreFini(c.alt)) {
        throw new Error("Coordonnées géodésiques (lat, lon, alt) invalides.");
    }
    if (c.lat < -90.0 || c.lat > 90.0 || c.lon < -180.0 || c.lon > 180.0) {
        throw new Error("Coordonnées géodésiques hors limites physiques.");
    }
    if (c.alt < -500.0 || c.alt > 100000.0) {
        throw new Error("Altitude géodésique hors limites physiques.");
    }
    const m = params.meteo || {};
    return {
        timestampUtc: params.timestampUtc,
        coords: { lat: c.lat, lon: c.lon, alt: c.alt },
        meteo: {
            tempC: estNombreFini(m.tempC) ? m.tempC : NaN,
            presHpa: estNombreFini(m.presHpa) && m.presHpa > 0.0 ? m.presHpa : NaN,
            humiditePct: estNombreFini(m.humiditePct) ? Math.max(0.0, Math.min(100.0, m.humiditePct)) : NaN,
            cloudCoverPct: estNombreFini(m.cloudCoverPct) ? Math.max(0.0, Math.min(100.0, m.cloudCoverPct)) : null
        }
    };
}

function obtenirCorpsAlias(dataBodies, nomsPossibles) {
    if (!dataBodies || typeof dataBodies !== 'object') return null;
    for (const nom of nomsPossibles) {
        if (Array.isArray(dataBodies[nom]) && dataBodies[nom].length > 0) {
            return dataBodies[nom];
        }
    }
    return null;
}

function trouverSegmentTchebychev(segments, tSec) {
    if (!Array.isArray(segments) || segments.length === 0 || !estNombreFini(tSec)) {
        return { segment: null, horsBornes: true };
    }
    const exact = segments.find(s =>
        s && estNombreFini(s.t_start) && estNombreFini(s.t_end) &&
        s.t_end > s.t_start && tSec >= s.t_start && tSec <= s.t_end
    );
    if (exact) return { segment: exact, horsBornes: false };
    const trie = segments
        .filter(s => s && estNombreFini(s.t_start) && estNombreFini(s.t_end))
        .sort((a, b) => a.t_start - b.t_start);
    if (trie.length === 0) return { segment: null, horsBornes: true };
    if (tSec < trie[0].t_start) return { segment: trie[0], horsBornes: true };
    return { segment: trie[trie.length - 1], horsBornes: true };
}

function evaluerChebyshevJS(c, x) {
    if (!Array.isArray(c) || c.length === 0) return 0.0;
    let b0 = 0.0, b1 = 0.0, b2 = 0.0;
    const twoX = 2.0 * x;
    for (let i = c.length - 1; i >= 1; i--) {
        b2 = b1;
        b1 = b0;
        b0 = twoX * b1 - b2 + (estNombreFini(c[i]) ? c[i] : 0.0);
    }
    const c0 = estNombreFini(c[0]) ? c[0] : 0.0;
    return c0 + x * b0 - b1;
}

function evaluerSegmentJS(seg, tSec) {
    const denom = seg.t_end - seg.t_start;
    if (!estNombreFini(denom) || Math.abs(denom) < 1e-9) {
        return [NaN, NaN, NaN, NaN, NaN, NaN];
    }
    const x = (2.0 * tSec - (seg.t_start + seg.t_end)) / denom;
    const nx = Math.max(-1.0, Math.min(1.0, x));
    return [
        evaluerChebyshevJS(seg.cx, nx),
        evaluerChebyshevJS(seg.cy, nx),
        evaluerChebyshevJS(seg.cz, nx),
        evaluerChebyshevJS(seg.cvx, nx),
        evaluerChebyshevJS(seg.cvy, nx),
        evaluerChebyshevJS(seg.cvz, nx)
    ];
}

function determinerCodeVisibilite(elAppDeg, cloudCoverPct) {
    if (!estNombreFini(elAppDeg) || elAppDeg < 0.0) return 0;
    if (estNombreFini(cloudCoverPct) && cloudCoverPct >= 95.0) return 0;
    if (elAppDeg >= 10.0) return 1;
    if (elAppDeg >= 3.0) return 2;
    return 3;
}

function traiterCalculsWasmStricts(rawParams) {
    if (!jplMatrixData || !jplMatrixData.DATA) return;
    
if (segInfo.horsBornes) {
    alerteHorsBornes = true;
    resultatsAstres[nomLower] = {
        azim: null,
        azimuth: null,
        elevationGeometrique: null,
        elevationApparente: null,
        raDeg: null,
        decDeg: null,
        distanceAu: null,
        helioAu: helioAu,
        leverUT: null,
        coucherUT: null,
        crepusculeUT: null,
        dureeVisibiliteHeures: null,
        airMass: null,
        irradiance: null,
        magnitudeApparente: null,
        angularDiamArcsec: null,
        illuminatedFraction: null,
        moonPhasePct: null,
        astreAgeDays: null,
        radialVelocityKmS: null,
        ghaDeg: null,
        jde: null,
        deltaT: deltaTSeconds,
        gumBudget: null,
        horsBornesEphem: true,
        visibiliteCode: 0
    };
    return;
}

    const { timestampUtc, coords, meteo } = validerEntreesCalcul(rawParams);
    const timestampSec = timestampUtc / 1000.0;

    const ut1UtcSec = estNombreFini(iersEopCourant.ut1_utc_sec) ? iersEopCourant.ut1_utc_sec : 0.0;
    const deltaTSeconds = calculerDeltaTSecondes(timestampSec, estNombreFini(iersEopCourant.ut1_utc_sec) ? iersEopCourant.ut1_utc_sec : null);
    const xpArcsec = estNombreFini(iersEopCourant.xp_arcsec) ? iersEopCourant.xp_arcsec : 0.0;
    const ypArcsec = estNombreFini(iersEopCourant.yp_arcsec) ? iersEopCourant.yp_arcsec : 0.0;

    const tEphemerideSec = timestampSec + deltaTSeconds;
    const tUt1Sec = timestampSec + ut1UtcSec;

    const metricsPtr = Module._malloc(4 * 8);
    let gastDeg, obliquiteDeg, sunTrueLong, eqTempsMin;
    try {
        Module._calculerParametresSiderauxEtSolaires(tUt1Sec, coords.lon, deltaTSeconds, metricsPtr);
        eqTempsMin = lireDoubleFini(Module.HEAPF64, metricsPtr >> 3, 0, NaN);
        obliquiteDeg = lireDoubleFini(Module.HEAPF64, metricsPtr >> 3, 1, NaN);
        sunTrueLong = lireDoubleFini(Module.HEAPF64, metricsPtr >> 3, 2, NaN);
        gastDeg = lireDoubleFini(Module.HEAPF64, metricsPtr >> 3, 3, NaN);
    } finally {
        Module._free(metricsPtr);
    }

    let geoidOndulationM = null;
    const egmFn = (typeof Module._calculerOndulationGeoideEGM === 'function')
        ? Module._calculerOndulationGeoideEGM
        : ((typeof Module._calculerOndulationGeoid === 'function') ? Module._calculerOndulationGeoid : null);
    if (egmFn) {
        const rawGeoid = egmFn(coords.lat, coords.lon);
        if (estNombreFini(rawGeoid)) geoidOndulationM = parseFloat(rawGeoid.toFixed(2));
    }

    const wmmResult = (wmmPret && Array.isArray(wmmTableauCoeffs) && wmmTableauCoeffs.length > 0)
        ? calculerWMM2025Complet(coords.lat, coords.lon, coords.alt, timestampUtc, wmmTableauCoeffs)
        : null;

    const dataBodies = jplMatrixData.DATA;
    const soleilRes = trouverSegmentTchebychev(obtenirCorpsAlias(dataBodies, ["SOLEIL", "SUN", "soleil", "sun"]), tEphemerideSec);
    const luneRes = trouverSegmentTchebychev(obtenirCorpsAlias(dataBodies, ["LUNE", "MOON", "lune", "moon"]), tEphemerideSec);

    const soleilPv = soleilRes.segment ? evaluerSegmentJS(soleilRes.segment, tEphemerideSec) : [NaN, NaN, NaN, 0, 0, 0];
    const lunePv = luneRes.segment ? evaluerSegmentJS(luneRes.segment, tEphemerideSec) : [NaN, NaN, NaN, NaN, NaN, NaN];

    const sunGeoX = estNombreFini(soleilPv[0]) ? soleilPv[0] : 0.0;
    const sunGeoY = estNombreFini(soleilPv[1]) ? soleilPv[1] : 0.0;
    const sunGeoZ = estNombreFini(soleilPv[2]) ? soleilPv[2] : 0.0;
    const dSunEarthAu = Math.hypot(sunGeoX, sunGeoY, sunGeoZ) / UA_EN_KM;

    const moonGeoX = estNombreFini(lunePv[0]) ? lunePv[0] : NaN;
    const moonGeoY = estNombreFini(lunePv[1]) ? lunePv[1] : NaN;
    const moonGeoZ = estNombreFini(lunePv[2]) ? lunePv[2] : NaN;

    const resultatsAstres = {};
    let alerteHorsBornes = Boolean(soleilRes.horsBornes);

    const { offsetOutput, offsetBudget } = lireOffsetsStructureWasm();
    const baseOffset = wasmContextPtr;
    const f64 = Module.HEAPF64;
    const i32 = Module.HEAP32;
    const baseDoubleIdx = baseOffset >> 3;

    let budgetGumGlobal = null;

    Object.keys(dataBodies).forEach((nom) => {
        const nomLower = String(nom).toLowerCase();
        if (nomLower === 'terre' || nomLower === 'earth') return;

        const segInfo = trouverSegmentTchebychev(dataBodies[nom], tEphemerideSec);
        if (!segInfo.segment) return;
        if (segInfo.horsBornes) alerteHorsBornes = true;

        const pv = evaluerSegmentJS(segInfo.segment, tEphemerideSec);
        if (!estNombreFini(pv[0]) || !estNombreFini(pv[1]) || !estNombreFini(pv[2])) return;

        const xICRF = pv[0];
        const yICRF = pv[1];
        const zICRF = pv[2];
        const vx = estNombreFini(pv[3]) ? pv[3] : 0.0;
        const vy = estNombreFini(pv[4]) ? pv[4] : 0.0;
        const vz = estNombreFini(pv[5]) ? pv[5] : 0.0;

        let helioAu = null;
        let dSunAstroAu = 0.0;
        if (estNombreFini(soleilPv[0]) && estNombreFini(soleilPv[1]) && estNombreFini(soleilPv[2])) {
            helioAu = [
                (pv[0] - soleilPv[0]) / UA_EN_KM,
                (pv[1] - soleilPv[1]) / UA_EN_KM,
                (pv[2] - soleilPv[2]) / UA_EN_KM
            ];
            dSunAstroAu = Math.hypot(helioAu[0], helioAu[1], helioAu[2]);
        }

        let corpsType = 0;
        if (nomLower === 'soleil' || nomLower === 'sun') corpsType = 1;
        else if (nomLower === 'lune' || nomLower === 'moon') corpsType = 2;

        const rAstreKm = estNombreFini(segInfo.segment.rayon_km) && segInfo.segment.rayon_km > 0
            ? segInfo.segment.rayon_km
            : (RAYONS_CORPS_KM[nomLower] || 0.0);

        f64[baseDoubleIdx + 0] = xICRF;
        f64[baseDoubleIdx + 1] = yICRF;
        f64[baseDoubleIdx + 2] = zICRF;
        f64[baseDoubleIdx + 3] = vx;
        f64[baseDoubleIdx + 4] = vy;
        f64[baseDoubleIdx + 5] = vz;
        f64[baseDoubleIdx + 6] = 0.0;
        f64[baseDoubleIdx + 7] = 0.0;
        f64[baseDoubleIdx + 8] = 0.0;
        f64[baseDoubleIdx + 9] = coords.lat;
        f64[baseDoubleIdx + 10] = coords.lon;
        f64[baseDoubleIdx + 11] = coords.alt;
        f64[baseDoubleIdx + 12] = estNombreFini(gastDeg) ? (gastDeg * (Math.PI / 180.0)) : 0.0;
        f64[baseDoubleIdx + 13] = xpArcsec;
        f64[baseDoubleIdx + 14] = ypArcsec;
        f64[baseDoubleIdx + 15] = meteo.tempC;
        f64[baseDoubleIdx + 16] = meteo.presHpa;
        f64[baseDoubleIdx + 17] = meteo.humiditePct;
        f64[baseDoubleIdx + 18] = NaN;
        f64[baseDoubleIdx + 19] = NaN;

        i32[(baseOffset + 160) >> 2] = corpsType;

        f64[(baseOffset + 168) >> 3] = dSunAstroAu;
        f64[(baseOffset + 176) >> 3] = dSunEarthAu;
        f64[(baseOffset + 184) >> 3] = rAstreKm;
        f64[(baseOffset + 192) >> 3] = NaN;
        f64[(baseOffset + 200) >> 3] = NaN;
        f64[(baseOffset + 208) >> 3] = estNombreFini(obliquiteDeg) ? obliquiteDeg : NaN;
        f64[(baseOffset + 216) >> 3] = estNombreFini(sunTrueLong) ? sunTrueLong : NaN;
        f64[(baseOffset + 224) >> 3] = sunGeoX;
        f64[(baseOffset + 232) >> 3] = sunGeoY;
        f64[(baseOffset + 240) >> 3] = sunGeoZ;
        f64[(baseOffset + 248) >> 3] = moonGeoX;
        f64[(baseOffset + 256) >> 3] = moonGeoY;
        f64[(baseOffset + 264) >> 3] = moonGeoZ;
        f64[(baseOffset + 272) >> 3] = timestampSec;
        f64[(baseOffset + 280) >> 3] = deltaTSeconds;

        Module._executerCalculOptime(wasmContextPtr, 0.0);
        const outDoubleIdx = (baseOffset + offsetOutput) >> 3;
        const budgetIdx = (baseOffset + offsetBudget) >> 3;

        const azOut = lireDoubleOuNull(f64, outDoubleIdx, 0, 0);
        const elevGeomOut = lireDoubleOuNull(f64, outDoubleIdx, 1, 1);
        const elevRefrOut = lireDoubleOuNull(f64, outDoubleIdx, 2, 2);
        const raOut = lireDoubleOuNull(f64, outDoubleIdx, 3, 3);
        const decOut = lireDoubleOuNull(f64, outDoubleIdx, 4, 4);
        const distOut = lireDoubleOuNull(f64, outDoubleIdx, 5, 5);
        const leverOut = lireDoubleOuNull(f64, outDoubleIdx, 6, 6);
        const coucherOut = lireDoubleOuNull(f64, outDoubleIdx, 7, 7);
        const airMassOut = lireDoubleOuNull(f64, outDoubleIdx, 8, 8);
        const irradianceOut = lireDoubleOuNull(f64, outDoubleIdx, 9, 9);
        const deltaTOut = lireDoubleOuNull(f64, outDoubleIdx, 10, 10);
        const ghaOut = lireDoubleOuNull(f64, outDoubleIdx, 11, 11);
        const jdeOut = lireDoubleOuNull(f64, outDoubleIdx, 12, 12);
        const magAppOut = lireDoubleOuNull(f64, outDoubleIdx, 13, 13);
        const crepOut = lireDoubleOuNull(f64, outDoubleIdx, 17, 17);
        const visDurOut = lireDoubleOuNull(f64, outDoubleIdx, 18, 18);
        const angDiamOut = lireDoubleOuNull(f64, outDoubleIdx, 19, 19);
        const radVelOut = lireDoubleOuNull(f64, outDoubleIdx, 22, 22);

        const gumAstre = {
            rayleighLimitArcsec: lireDoubleOuNull(f64, budgetIdx, 0),
            thermalFlexureArcsec: lireDoubleOuNull(f64, budgetIdx, 1),
            osTimingErrorArcsec: lireDoubleOuNull(f64, budgetIdx, 2),
            sensorRobustSigmaArcsec: lireDoubleOuNull(f64, budgetIdx, 3),
            combinedUncertaintyArcsec: lireDoubleOuNull(f64, budgetIdx, 4),
            expandedUncertaintyArcsec: lireDoubleOuNull(f64, budgetIdx, 5)
        };
        if (corpsType === 1 || !budgetGumGlobal) budgetGumGlobal = gumAstre;

        resultatsAstres[nomLower] = {
            azim: azOut,
            azimuth: azOut,
            elevationGeometrique: elevGeomOut,
            elevationApparente: elevRefrOut,
            raDeg: raOut,
            decDeg: decOut,
            distanceAu: (estNombreFini(distOut) && distOut > 0) ? distOut : null,
            helioAu: helioAu,
            leverUT: (estNombreFini(leverOut) && leverOut >= 0) ? leverOut : null,
            coucherUT: (estNombreFini(coucherOut) && coucherOut >= 0) ? coucherOut : null,
            crepusculeUT: (estNombreFini(crepOut) && crepOut >= 0) ? crepOut : null,
            dureeVisibiliteHeures: (estNombreFini(visDurOut) && visDurOut >= 0) ? visDurOut : null,
            airMass: (estNombreFini(airMassOut) && airMassOut > 0) ? airMassOut : null,
            irradiance: (estNombreFini(irradianceOut) && irradianceOut >= 0) ? irradianceOut : null,
            magnitudeApparente: estNombreFini(magAppOut) ? magAppOut : null,
            angularDiamArcsec: (estNombreFini(angDiamOut) && angDiamOut > 0) ? angDiamOut : null,
            illuminatedFraction: null,
            moonPhasePct: null,
            astreAgeDays: null,
            radialVelocityKmS: radVelOut,
            ghaDeg: ghaOut,
            jde: jdeOut,
            deltaT: estNombreFini(deltaTOut) ? deltaTOut : deltaTSeconds,
            gumBudget: gumAstre,
            horsBornesEphem: segInfo.horsBornes,
            visibiliteCode: determinerCodeVisibilite(elevRefrOut, meteo.cloudCoverPct)
        };
    });

    self.postMessage({
        type: 'RESULTS_COMPUTE',
        bodies: resultatsAstres,
        wmm: wmmResult,
        geoidOndulationM: geoidOndulationM,
        gumBudget: budgetGumGlobal,
        horsBornesEphem: alerteHorsBornes,
        metrics: {
            gastDeg: estNombreFini(gastDeg) ? gastDeg : null,
            obliquiteDeg: estNombreFini(obliquiteDeg) ? obliquiteDeg : null,
            eqTempsMin: estNombreFini(eqTempsMin) ? eqTempsMin : null,
            longSolaireDeg: estNombreFini(sunTrueLong) ? sunTrueLong : null
        }
    });
}
