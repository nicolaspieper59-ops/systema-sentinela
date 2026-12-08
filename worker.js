/**
 * SYSTEMA SENTINELA — WEB WORKER KERNEL (v19.76 - Validation & Champs complets)
 */

let jplMatrixData = null;
let wmmTableauCoeffs = null;
let egmTableauCoeffs = null;
let wasmPret = false;
let wmmPret = false;
let wasmContextPtr = null;
let iersEopCourant = { xp_arcsec: 0.0, yp_arcsec: 0.0, ut1_utc_sec: -0.0547 };

const RAYONS_CORPS_KM = {
    soleil: 696340.0, sun: 696340.0,
    lune: 1737.4, moon: 1737.4,
    mercure: 2439.7, mercury: 2439.7,
    venus: 6051.8,
    mars: 3389.5,
    jupiter: 69911.0,
    saturne: 58232.0, saturn: 58232.0,
    uranus: 25362.0,
    neptune: 24622.0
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
                        xp_arcsec: estNombreFini(eop.xp_arcsec) ? eop.xp_arcsec : 0.0,
                        yp_arcsec: estNombreFini(eop.yp_arcsec) ? eop.yp_arcsec : 0.0,
                        ut1_utc_sec: estNombreFini(eop.ut1_utc_sec) ? eop.ut1_utc_sec : -0.0547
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
                if (!wasmPret || !wmmPret || !wmmTableauCoeffs || !wasmContextPtr) return;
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

function lireDoubleFini(f64, baseDoubleIdx, offsetIdx, fallback = 0.0) {
    const val = f64[baseDoubleIdx + offsetIdx];
    return estNombreFini(val) ? val : fallback;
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
    const m = params.meteo || {};
    return {
        timestampUtc: params.timestampUtc,
        coords: { lat: c.lat, lon: c.lon, alt: c.alt },
        meteo: {
            tempC: estNombreFini(m.tempC) ? m.tempC : 15.0,
            presHpa: estNombreFini(m.presHpa) && m.presHpa > 0.0 ? m.presHpa : 1013.25,
            humiditePct: estNombreFini(m.humiditePct) ? Math.max(0.0, Math.min(100.0, m.humiditePct)) : 50.0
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
    if (exact) {
        return { segment: exact, horsBornes: false };
    }
    // Repli borné au segment le plus proche sans extrapolation silencieuse non signalée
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
        return [0.0, 0.0, 0.0, 0.0, 0.0, 0.0];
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

function determinerCodeVisibilite(elAppDeg) {
    if (!estNombreFini(elAppDeg) || elAppDeg < 0.0) return 0; // Invisible / sous l'horizon
    if (elAppDeg >= 10.0) return 1; // Œil nu / dégagé
    if (elAppDeg >= 3.0) return 2;  // Jumelles / basse élévation
    return 3;                        // Télescope / horizon ras
}

function traiterCalculsWasmStricts(rawParams) {
    if (!jplMatrixData || !jplMatrixData.DATA) return;

    const { timestampUtc, coords, meteo } = validerEntreesCalcul(rawParams);
    const timestampSec = timestampUtc / 1000.0;
    const deltaTSeconds = 69.184;
    const ut1UtcSec = estNombreFini(iersEopCourant.ut1_utc_sec) ? iersEopCourant.ut1_utc_sec : -0.0547;
    const tEphemerideSec = timestampSec + (deltaTSeconds + ut1UtcSec);

    const metricsPtr = Module._malloc(4 * 8);
    let gastDeg, obliquiteDeg, sunTrueLong, eqTempsMin;
    try {
        Module._calculerParametresSiderauxEtSolaires(timestampSec, coords.lon, deltaTSeconds, metricsPtr);
        eqTempsMin = lireDoubleFini(Module.HEAPF64, metricsPtr >> 3, 0, 0.0);
        obliquiteDeg = lireDoubleFini(Module.HEAPF64, metricsPtr >> 3, 1, 0.0);
        sunTrueLong = lireDoubleFini(Module.HEAPF64, metricsPtr >> 3, 2, 0.0);
        gastDeg = lireDoubleFini(Module.HEAPF64, metricsPtr >> 3, 3, 0.0);
    } finally {
        Module._free(metricsPtr);
    }

    let geoidOndulationM = 0.0;
    if (typeof Module._calculerOndulationGeoideEGM === 'function') {
        const rawGeoid = Module._calculerOndulationGeoideEGM(coords.lat, coords.lon);
        geoidOndulationM = estNombreFini(rawGeoid) ? rawGeoid : 0.0;
    }

    const dataBodies = jplMatrixData.DATA;
    const terreRes = trouverSegmentTchebychev(obtenirCorpsAlias(dataBodies, ["TERRE", "EARTH"]), tEphemerideSec);
    const soleilRes = trouverSegmentTchebychev(obtenirCorpsAlias(dataBodies, ["SOLEIL", "SUN"]), tEphemerideSec);

    const terrePv = terreRes.segment ? evaluerSegmentJS(terreRes.segment, tEphemerideSec) : [0, 0, 0, 0, 0, 0];
    const soleilPv = soleilRes.segment ? evaluerSegmentJS(soleilRes.segment, tEphemerideSec) : [0, 0, 0, 0, 0, 0];

    const sunGeoX = soleilPv[0] - terrePv[0];
    const sunGeoY = soleilPv[1] - terrePv[1];
    const sunGeoZ = soleilPv[2] - terrePv[2];

    const resultatsAstres = {};
    let alerteHorsBornes = Boolean(terreRes.horsBornes || soleilRes.horsBornes);

    Object.keys(dataBodies).forEach((nom) => {
        const nomLower = String(nom).toLowerCase();
        const segInfo = trouverSegmentTchebychev(dataBodies[nom], tEphemerideSec);
        if (!segInfo.segment) return;
        if (segInfo.horsBornes) alerteHorsBornes = true;

        const pv = evaluerSegmentJS(segInfo.segment, tEphemerideSec);
        const xICRF = pv[0] - terrePv[0];
        const yICRF = pv[1] - terrePv[1];
        const zICRF = pv[2] - terrePv[2];
        const vx = pv[3] - terrePv[3];
        const vy = pv[4] - terrePv[4];
        const vz = pv[5] - terrePv[5];

        let corpsType = 0;
        if (nomLower === 'soleil' || nomLower === 'sun') corpsType = 1;
        else if (nomLower === 'lune' || nomLower === 'moon') corpsType = 2;

        const rAstreKm = RAYONS_CORPS_KM[nomLower] || 0.0;

        const baseOffset = wasmContextPtr;
        const f64 = Module.HEAPF64;
        const i32 = Module.HEAP32;
        const baseDoubleIdx = baseOffset >> 3;

        f64[baseDoubleIdx + 0] = xICRF;
        f64[baseDoubleIdx + 1] = yICRF;
        f64[baseDoubleIdx + 2] = zICRF;
        f64[baseDoubleIdx + 3] = vx;
        f64[baseDoubleIdx + 4] = vy;
        f64[baseDoubleIdx + 5] = vz;
        f64[baseDoubleIdx + 6] = terrePv[3] || 0.0;
        f64[baseDoubleIdx + 7] = terrePv[4] || 0.0;
        f64[baseDoubleIdx + 8] = terrePv[5] || 0.0;
        f64[baseDoubleIdx + 9] = coords.lat;
        f64[baseDoubleIdx + 10] = coords.lon;
        f64[baseDoubleIdx + 11] = coords.alt;
        f64[baseDoubleIdx + 12] = gastDeg * (Math.PI / 180.0);
        f64[baseDoubleIdx + 13] = iersEopCourant.xp_arcsec;
        f64[baseDoubleIdx + 14] = iersEopCourant.yp_arcsec;
        f64[baseDoubleIdx + 15] = meteo.tempC;
        f64[baseDoubleIdx + 16] = meteo.presHpa;
        f64[baseDoubleIdx + 17] = meteo.humiditePct;
        f64[baseDoubleIdx + 18] = 0.15;
        f64[baseDoubleIdx + 19] = 0.0;

        // Vecteurs solaires géocentriques et rayon de l'astre
        f64[(baseOffset + 168) >> 3] = sunGeoX;
        f64[(baseOffset + 176) >> 3] = sunGeoY;
        f64[(baseOffset + 184) >> 3] = sunGeoZ;
        f64[(baseOffset + 192) >> 3] = rAstreKm;

        i32[(baseOffset + 288) >> 2] = corpsType;

        Module._executerCalculOptime(wasmContextPtr, 0.1);
        const outDoubleIdx = (baseOffset + 296) >> 3;

        const azOut = lireDoubleFini(f64, outDoubleIdx, 0, 0.0);
        const elevRefrOut = lireDoubleFini(f64, outDoubleIdx, 2, 0.0);
        const raOut = lireDoubleFini(f64, outDoubleIdx, 3, 0.0);
        const decOut = lireDoubleFini(f64, outDoubleIdx, 4, 0.0);
        const distOut = lireDoubleFini(f64, outDoubleIdx, 5, 0.0);

        const leverUtOut = lireDoubleFini(f64, outDoubleIdx, 6, -1.0);
        const coucherUtOut = lireDoubleFini(f64, outDoubleIdx, 7, -1.0);
        const airMassOut = lireDoubleFini(f64, outDoubleIdx, 8, 0.0);
        const deltaTOut = lireDoubleFini(f64, outDoubleIdx, 10, deltaTSeconds);
        const jdeOut = lireDoubleFini(f64, outDoubleIdx, 12, 2440587.5 + (timestampSec + deltaTSeconds) / 86400.0);
        const moonPhaseOut = lireDoubleFini(f64, outDoubleIdx, 15, 0.0);
        const astreAgeOut = lireDoubleFini(f64, outDoubleIdx, 16, 0.0);
        const crepusculeUtOut = lireDoubleFini(f64, outDoubleIdx, 17, -1.0);
        const dureeVisOut = lireDoubleFini(f64, outDoubleIdx, 18, 0.0);
        const angDiamOut = lireDoubleFini(f64, outDoubleIdx, 19, 0.0);
        const illumFracOut = lireDoubleFini(f64, outDoubleIdx, 21, 0.0);
        const radVelOut = lireDoubleFini(f64, outDoubleIdx, 22, 0.0);

        resultatsAstres[nomLower] = {
            azim: azOut,
            azimuth: azOut,
            elevationApparente: elevRefrOut,
            raDeg: raOut,
            decDeg: decOut,
            distanceAu: distOut,
            leverUT: leverUtOut,
            coucherUT: coucherUtOut,
            crepusculeUT: crepusculeUtOut,
            dureeVisibiliteHeures: dureeVisOut,
            airMass: airMassOut,
            angularDiamArcsec: angDiamOut,
            illuminatedFraction: illumFracOut,
            moonPhasePct: moonPhaseOut,
            astreAgeDays: astreAgeOut,
            radialVelocityKmS: radVelOut,
            jde: jdeOut,
            deltaT: deltaTOut,
            horsBornesEphem: segInfo.horsBornes,
            visibiliteCode: determinerCodeVisibilite(elevRefrOut)
        };
    });

    self.postMessage({
        type: 'RESULTS_COMPUTE',
        bodies: resultatsAstres,
        geoidOndulationM: estNombreFini(geoidOndulationM) ? parseFloat(geoidOndulationM.toFixed(2)) : 0.0,
        horsBornesEphem: alerteHorsBornes,
        metrics: {
            gastDeg: estNombreFini(gastDeg) ? gastDeg : 0.0,
            obliquiteDeg: estNombreFini(obliquiteDeg) ? obliquiteDeg : 0.0,
            eqTempsMin: estNombreFini(eqTempsMin) ? eqTempsMin : 0.0,
            longSolaireDeg: estNombreFini(sunTrueLong) ? sunTrueLong : 0.0
        }
    });
}
