/**
 * SYSTEMA SENTINELA — WEB WORKER KERNEL (v19.62 - Sub-Arcsec Rigorous Wasm & Geocentric Guard)
 */

let jplMatrixData = null;
let wmmTableauCoeffs = null;
let egmTableauCoeffs = null;
let wasmPret = false;
let wmmPret = false;
let iersEopCourant = { xp_arcsec: 0.0, yp_arcsec: 0.0, ut1_utc_sec: -0.0547 };

var Module = {
    onRuntimeInitialized: function() {
        wasmPret = true;
        self.postMessage({ type: 'WORKER_READY' });
    }
};

importScripts('./wasm_astronomie.js');

self.onmessage = function (e) {
    try {
        const data = e.data;
        if (!data) return;

        switch (data.type) {
            case 'UPDATE_JPL_MATRIX':
                if (!data.matrix || !data.matrix.DATA) throw new Error("Matrice JPL invalide.");
                jplMatrixData = data.matrix;
                if (data.matrix.ALMANACH && data.matrix.ALMANACH.iers_eop) {
                    iersEopCourant = data.matrix.ALMANACH.iers_eop;
                }
                self.postMessage({ type: 'JPL_MATRIX_UPDATED' });
                break;

            case 'UPDATE_IERS_EOP':
                if (data.eop) iersEopCourant = data.eop;
                break;

            case 'LOAD_WMM_COF_TEXT':
                wmmTableauCoeffs = analyserTexteWMMStricte(data.text);
                wmmPret = true;
                self.postMessage({ type: 'WMM_LOADED', status: 'success' });
                break;

            case 'LOAD_EGM_GFC_TEXT':
                egmTableauCoeffs = analyserTexteEGM2008Stricte(data.text);
                if (typeof Module._chargerCoefficientsEGM === 'function' && egmTableauCoeffs) {
                    injecterCoefficientsEGMWasm(egmTableauCoeffs);
                }
                self.postMessage({ type: 'EGM_LOADED', status: 'success' });
                break;

            case 'COMPUTE':
                if (!wasmPret || !wmmPret || !wmmTableauCoeffs) return;
                traiterCalculsWasmStricts(data);
                break;
        }
    } catch (erreur) {
        self.postMessage({ type: 'FATAL_ERROR', message: erreur.message });
    }
};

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
            if (!isNaN(n) && !isNaN(m) && n <= 12) {
                coeffs.push({ n: n, m: m, gnm: parseFloat(elements[2]), hnm: parseFloat(elements[3]), dgnm: parseFloat(elements[4]), dhnm: parseFloat(elements[5]) });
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
            if (!isNaN(n) && !isNaN(m) && n <= 180) {
                nArr.push(n); mArr.push(m); cArr.push(parseFloat(elements[3])); sArr.push(parseFloat(elements[4]));
            }
        }
    }
    return { nArr, mArr, cArr, sArr };
}

function injecterCoefficientsEGMWasm(egm) {
    const count = egm.nArr.length;
    const nPtr = Module._malloc(count * 4);
    const mPtr = Module._malloc(count * 4);
    const cPtr = Module._malloc(count * 8);
function traiterCalculsWasmStricts(params) {
    if (!jplMatrixData || !jplMatrixData.DATA) return;
    const ts = params.timestampUtc;
    const coords = params.coords;
    const meteo = params.meteo || { tempC: 15.0, presHpa: 1013.25, humiditePct: 50.0 };
    const timestampSec = ts / 1000.0;
    const deltaTSeconds = 69.184;
    const ut1UtcSec = (iersEopCourant && typeof iersEopCourant.ut1_utc_sec === 'number') ? iersEopCourant.ut1_utc_sec : -0.0547;
    const ttMinusUtc = deltaTSeconds + ut1UtcSec;
    const tEphemerideSec = timestampSec + ttMinusUtc;

    // 1. Calcul des paramètres sidéraux et solaires globaux
    const metricsPtr = Module._malloc(40);
    let gastDeg, obliquiteDeg, sunTrueLong, eqTempsMin;
    try {
        Module._calculerParametresSiderauxEtSolaires(timestampSec, coords.lon, deltaTSeconds, metricsPtr);
        eqTempsMin = Module.HEAPF64[metricsPtr >> 3];
        obliquiteDeg = Module.HEAPF64[(metricsPtr >> 3) + 1];
        sunTrueLong = Module.HEAPF64[(metricsPtr >> 3 + 2)];
        gastDeg = Module.HEAPF64[(metricsPtr >> 3) + 3];
    } finally {
        Module._free(metricsPtr);
    }

    let geoidOndulationM = 0.0;
    if (typeof Module._calculerOndulationGeoideEGM === 'function') {
        geoidOndulationM = Module._calculerOndulationGeoideEGM(coords.lat, coords.lon);
    }

    // 2. Extraction des positions géocentriques de la Terre et du Soleil pour les corrections relativistes
    const dataBodies = jplMatrixData.DATA;
    let terreSegment = trouverSegmentTchebychev(dataBodies["TERRE"] || dataBodies["EARTH"], tEphemerideSec);
    let soleilSegment = trouverSegmentTchebychev(dataBodies["SOLEIL"] || dataBodies["SUN"], tEphemerideSec);

    let terrePosVel = terreSegment ? evaluerSegmentJS(terreSegment, tEphemerideSec) : [0,0,0,0,0,0];
    let soleilPosVel = soleilSegment ? evaluerSegmentJS(soleilSegment, tEphemerideSec) : [0,0,0,0,0,0];

    // Distance Terre-Soleil en UA
    const dSunEarthKm = Math.hypot(terrePosVel[0], terrePosVel[1], terrePosVel[2]);
    const dSunEarthUA = dSunEarthKm / 149597870.7;

    const resultatsAstres = {};
    const resultatsBrutsArray = [];
    const nomsCibles = Object.keys(dataBodies);

    // 3. Boucle de calcul rigoureuse pour chaque corps céleste
    nomsCibles.forEach((nom, idx) => {
        const segments = dataBodies[nom];
        const seg = trouverSegmentTchebychev(segments, tEphemerideSec);
        if (!seg) return;

        const pv = evaluerSegmentJS(seg, tEphemerideSec);
        const xICRF = pv[0] - terrePosVel[0]; // Position relative géocentrique ICRF
        const yICRF = pv[1] - terrePosVel[1];
        const zICRF = pv[2] - terrePosVel[2];
        const vx = pv[3] - terrePosVel[3];
        const vy = pv[4] - terrePosVel[4];
        const vz = pv[5] - terrePosVel[5];

        const corpsType = (nom === 'SOLEIL') ? 1 : (nom === 'LUNE' ? 2 : 0);
        const resPtr = Module._malloc(320); // Allocation de la structure AstroResult C++

        try {
            Module._calculerDepuisECEF(
                xICRF, yICRF, zICRF, vx, vy, vz,
                terrePosVel[3], terrePosVel[4], terrePosVel[5],
                coords.lat, coords.lon, coords.alt,
                gastDeg * (Math.PI / 180.0), iersEopCourant.xp_arcsec, iersEopCourant.yp_arcsec,
                meteo.tempC, meteo.presHpa, meteo.humiditePct, 0.15,
                obtenirMagnitudeIntrinseque(nom), corpsType,
                dSunEarthUA, dSunEarthUA, seg.rayon_km || 1000.0,
                365.25, 0.0167, obliquiteDeg, sunTrueLong,
                soleilPosVel[0], soleilPosVel[1], soleilPosVel[2],
                timestampSec, deltaTSeconds, resPtr
            );

            // Lecture des champs de la structure AstroResult retournée par le Wasm
            const r = {
                azim: Module.HEAPF64[resPtr >> 3],
                elevationApparente: Module.HEAPF64[(resPtr >> 3) + 2], // elevRefractee
                raDeg: Module.HEAPF64[(resPtr >> 3) + 3],
                decDeg: Module.HEAPF64[(resPtr >> 3) + 4],
                distanceAu: Module.HEAPF64[(resPtr >> 3) + 5],
                airMass: Module.HEAPF64[(resPtr >> 3) + 8],
                magnitude: Module.HEAPF64[(resPtr >> 3) + 13],
                angularDiamArcsec: Module.HEAPF64[(resPtr >> 3) + 19],
                illuminatedFraction: Module.HEAPF64[(resPtr >> 3) + 21],
                visibiliteCode: Module.HEAP32[(resPtr >> 3) + 26]
            };
            resultatsAstres[nom.toLowerCase()] = r;
        } finally {
            Module._free(resPtr);
        }
    });

    self.postMessage({
        type: 'RESULTS_COMPUTE',
        bodies: resultatsAstres,
        geoidOndulationM: parseFloat(geoidOndulationM.toFixed(2)),
        metrics: { gastDeg, obliquiteDeg, eqTempsMin, longSolaireDeg: sunTrueLong }
    });
}

// Fonctions utilitaires d'évaluation Tchebychev côté JS (secours ou couplage rapide)
function trouverSegmentTchebychev(segments, tSec) {
    if (!segments) return null;
    return segments.find(s => tSec >= s.t_start && tSec <= s.t_end) || segments[0];
}

function evaluerChebyshevJS(c, x) {
    let b0 = 0, b1 = 0, b2 = 0;
    const twoX = 2 * x;
    for (let i = c.length - 1; i >= 1; i--) {
        b2 = b1; b1 = b0;
        b0 = twoX * b1 - b2 + c[i];
    }
    return c[0] + x * b0 - b1;
}

function evaluerSegmentJS(seg, tSec) {
    const x = (2.0 * tSec - (seg.t_start + seg.t_end)) / (seg.t_end - seg.t_start);
    const nx = Math.max(-1, Math.min(1, x));
    return [
        evaluerChebyshevJS(seg.cx, nx),
        evaluerChebyshevJS(seg.cy, nx),
        evaluerChebyshevJS(seg.cz, nx),
        evaluerChebyshevJS(seg.cvx, nx),
        evaluerChebyshevJS(seg.cvy, nx),
        evaluerChebyshevJS(seg.cvz, nx)
    ];
}

function obtenirMagnitudeIntrinseque(nom) {
    const mags = { "SOLEIL": -26.74, "LUNE": -12.74, "MERCURE": -0.42, "VENUS": -4.40, "MARS": -1.52, "JUPITER": -2.70, "SATURNE": -0.27 };
    return mags[nom] || 0.0;
}
function traiterCalculsWasmStricts(params) {
    if (!jplMatrixData || !jplMatrixData.DATA) return;
    const ts = params.timestampUtc;
    const coords = params.coords;
    const meteo = params.meteo || { tempC: 15.0, presHpa: 1013.25, humiditePct: 50.0 };
    const timestampSec = ts / 1000.0;
    const deltaTSeconds = 69.184;
    const ut1UtcSec = (iersEopCourant && typeof iersEopCourant.ut1_utc_sec === 'number') ? iersEopCourant.ut1_utc_sec : -0.0547;
    const tEphemerideSec = timestampSec + (deltaTSeconds + ut1UtcSec);

    // 1. Paramètres sidéraux et solaires globaux
    const metricsPtr = Module._malloc(40);
    let gastDeg, obliquiteDeg, sunTrueLong;
    try {
        Module._calculerParametresSiderauxEtSolaires(timestampSec, coords.lon, deltaTSeconds, metricsPtr);
        obliquiteDeg = Module.HEAPF64[(metricsPtr >> 3) + 1];
        sunTrueLong = Module.HEAPF64[(metricsPtr >> 3) + 2];
        gastDeg = Module.HEAPF64[(metricsPtr >> 3) + 3];
    } finally {
        Module._free(metricsPtr);
    }

    // 2. Extraction Terre et Soleil pour les corrections relativistes et marées
    const dataBodies = jplMatrixData.DATA;
    let terreSeg = trouverSegmentTchebychev(dataBodies["TERRE"] || dataBodies["EARTH"], tEphemerideSec);
    let luneSeg = trouverSegmentTchebychev(dataBodies["LUNE"] || dataBodies["MOON"], tEphemerideSec);
    let soleilSeg = trouverSegmentTchebychev(dataBodies["SOLEIL"] || dataBodies["SUN"], tEphemerideSec);

    let terrePv = terreSeg ? evaluerSegmentJS(terreSeg, tEphemerideSec) : [0,0,0,0,0,0];
    let lunePv  = luneSeg  ? evaluerSegmentJS(luneSeg, tEphemerideSec)  : [0,0,0,0,0,0];
    let soleilPv = soleilSeg ? evaluerSegmentJS(soleilSeg, tEphemerideSec) : [0,0,0,0,0,0];

    const dSunEarthKm = Math.hypot(terrePv[0], terrePv[1], terrePv[2]);
    const dSunEarthUA = dSunEarthKm / 149597870.7;

    const resultatsAstres = {};
    Object.keys(dataBodies).forEach((nom) => {
        const seg = trouverSegmentTchebychev(dataBodies[nom], tEphemerideSec);
        if (!seg) return;

        const pv = evaluerSegmentJS(seg, tEphemerideSec);
        const xICRF = pv[0] - terrePv[0];
        const yICRF = pv[1] - terrePv[1];
        const zICRF = pv[2] - terrePv[2];
        const vx = pv[3] - terrePv[3];
        const vy = pv[4] - terrePv[4];
        const vz = pv[5] - terrePv[5];

        const corpsType = (nom === 'SOLEIL') ? 1 : (nom === 'LUNE' ? 2 : 0);
        const resPtr = Module._malloc(320);

        try {
            Module._calculerDepuisECEF(
                xICRF, yICRF, zICRF, vx, vy, vz,
                terrePv[3], terrePv[4], terrePv[5],
                coords.lat, coords.lon, coords.alt,
                gastDeg * (Math.PI / 180.0), iersEopCourant.xp_arcsec, iersEopCourant.yp_arcsec,
                meteo.tempC, meteo.presHpa, meteo.humiditePct, 0.15,
                0.0, corpsType, dSunEarthUA, dSunEarthUA, seg.rayon_km || 1000.0,
                365.25, 0.0167, obliquiteDeg, sunTrueLong,
                soleilPv[0] - terrePv[0], soleilPv[1] - terrePv[1], soleilPv[2] - terrePv[2],
                timestampSec, deltaTSeconds, resPtr
            );

            resultatsAstres[nom.toLowerCase()] = {
                azim: Module.HEAPF64[resPtr >> 3],
                elevationApparente: Module.HEAPF64[(resPtr >> 3) + 2],
                raDeg: Module.HEAPF64[(resPtr >> 3) + 3],
                decDeg: Module.HEAPF64[(resPtr >> 3) + 4],
                distanceAu: Module.HEAPF64[(resPtr >> 3) + 5],
                magnitude: Module.HEAPF64[(resPtr >> 3) + 13],
                visibiliteCode: Module.HEAP32[(resPtr >> 3) + 26]
            };
        } finally {
            Module._free(resPtr);
        }
    });

    self.postMessage({
        type: 'RESULTS_COMPUTE',
        bodies: resultatsAstres,
        metrics: { gastDeg, obliquiteDeg, longSolaireDeg: sunTrueLong }
    });
}

function trouverSegmentTchebychev(segments, tSec) {
    if (!segments) return null;
    return segments.find(s => tSec >= s.t_start && tSec <= s.t_end) || segments[0];
}

function evaluerChebyshevJS(c, x) {
    let b0 = 0, b1 = 0, b2 = 0;
    const twoX = 2 * x;
    for (let i = c.length - 1; i >= 1; i--) {
        b2 = b1; b1 = b0;
        b0 = twoX * b1 - b2 + c[i];
    }
    return c[0] + x * b0 - b1;
}

function evaluerSegmentJS(seg, tSec) {
    const x = (2.0 * tSec - (seg.t_start + seg.t_end)) / (seg.t_end - seg.t_start);
    const nx = Math.max(-1, Math.min(1, x));
    return [
        evaluerChebyshevJS(seg.cx, nx), evaluerChebyshevJS(seg.cy, nx), evaluerChebyshevJS(seg.cz, nx),
        evaluerChebyshevJS(seg.cvx, nx), evaluerChebyshevJS(seg.cvy, nx), evaluerChebyshevJS(seg.cvz, nx)
    ];
}
