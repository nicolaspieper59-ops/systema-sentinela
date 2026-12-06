/**
 * SYSTEMA SENTINELA — WEB WORKER KERNEL (v19.73 - Fully Corrected & Rigorous)
 */

let jplMatrixData = null;
let wmmTableauCoeffs = null;
let egmTableauCoeffs = null;
let wasmPret = false;
let wmmPret = false;
let wasmContextPtr = null;
let iersEopCourant = { xp_arcsec: 0.0, yp_arcsec: 0.0, ut1_utc_sec: -0.0547 };

var Module = {
    onRuntimeInitialized: function() {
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
                if (!wasmPret || !wmmPret || !wmmTableauCoeffs || !wasmContextPtr) return;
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
    const sPtr = Module._malloc(count * 8);

    Module.HEAP32.set(new Int32Array(egm.nArr), nPtr >> 2);
    Module.HEAP32.set(new Int32Array(egm.mArr), mPtr >> 2);
    Module.HEAPF64.set(new Float64Array(egm.cArr), cPtr >> 3);
    Module.HEAPF64.set(new Float64Array(egm.sArr), sPtr >> 3);

    Module._chargerCoefficientsEGM(nPtr, mPtr, cPtr, sPtr, count);

    Module._free(nPtr);
    Module._free(mPtr);
    Module._free(cPtr);
    Module._free(sPtr);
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

    // 1. Calcul des paramètres sidéraux et solaires globaux
    const metricsPtr = Module._malloc(40);
    let gastDeg, obliquiteDeg, sunTrueLong, eqTempsMin;
    try {
        Module._calculerParametresSiderauxEtSolaires(timestampSec, coords.lon, deltaTSeconds, metricsPtr);
        eqTempsMin = Module.HEAPF64[metricsPtr >> 3];
        obliquiteDeg = Module.HEAPF64[(metricsPtr >> 3) + 1];
        sunTrueLong = Module.HEAPF64[(metricsPtr >> 3) + 2];
        gastDeg = Module.HEAPF64[(metricsPtr >> 3) + 3];
    } finally {
        Module._free(metricsPtr);
    }

    let geoidOndulationM = 0.0;
    if (typeof Module._calculerOndulationGeoideEGM === 'function') {
        geoidOndulationM = Module._calculerOndulationGeoideEGM(coords.lat, coords.lon);
    }

    // 2. Extraction des positions géocentriques de la Terre, de la Lune et du Soleil
    const dataBodies = jplMatrixData.DATA;
    let terreSeg = trouverSegmentTchebychev(dataBodies["TERRE"] || dataBodies["EARTH"], tEphemerideSec);
    let soleilSeg = trouverSegmentTchebychev(dataBodies["SOLEIL"] || dataBodies["SUN"], tEphemerideSec);
    let luneSeg = trouverSegmentTchebychev(dataBodies["LUNE"] || dataBodies["MOON"], tEphemerideSec);

    let terrePv = terreSeg ? evaluerSegmentJS(terreSeg, tEphemerideSec) : [0,0,0,0,0,0];
    let soleilPv = soleilSeg ? evaluerSegmentJS(soleilSeg, tEphemerideSec) : [0,0,0,0,0,0];
    let lunePv = luneSeg ? evaluerSegmentJS(luneSeg, tEphemerideSec) : [0,0,0,0,0,0];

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

        // Injection directe dans la structure persistante (zéro allocation par astre)
        const baseOffset = wasmContextPtr;
        const f64 = Module.HEAPF64;
        const i32 = Module.HEAP32;

        // AstroInputParams (offset 0)
        f64[(baseOffset >> 3) + 0] = xICRF;
        f64[(baseOffset >> 3) + 1] = yICRF;
        f64[(baseOffset >> 3) + 2] = zICRF;
        f64[(baseOffset >> 3) + 3] = vx;
        f64[(baseOffset >> 3) + 4] = vy;
        f64[(baseOffset >> 3) + 5] = vz;
        f64[(baseOffset >> 3) + 6] = terrePv[3];
        f64[(baseOffset >> 3) + 7] = terrePv[4];
        f64[(baseOffset >> 3) + 8] = terrePv[5];
        f64[(baseOffset >> 3) + 9] = coords.lat;
        f64[(baseOffset >> 3) + 10] = coords.lon;
        f64[(baseOffset >> 3) + 11] = coords.alt;
        f64[(baseOffset >> 3) + 12] = gastDeg * (Math.PI / 180.0);
        f64[(baseOffset >> 3) + 13] = iersEopCourant.xp_arcsec;
        f64[(baseOffset >> 3) + 14] = iersEopCourant.yp_arcsec;
        f64[(baseOffset >> 3) + 15] = meteo.tempC;
        f64[(baseOffset >> 3) + 16] = meteo.presHpa;
        f64[(baseOffset >> 3) + 17] = meteo.humiditePct;
        f64[(baseOffset >> 3) + 18] = 0.15; // extinction
        f64[(baseOffset >> 3) + 19] = obtenirMagnitudeIntrinseque(nom);
        i32[(baseOffset >> 2) + 40] = corpsType;
        f64[(baseOffset >> 3) + 21] = dSunEarthUA;
        f64[(baseOffset >> 3) + 22] = dSunEarthUA;
        f64[(baseOffset >> 3) + 23] = seg.rayon_km || 1000.0;
        f64[(baseOffset >> 3) + 24] = 365.25;
        f64[(baseOffset >> 3) + 25] = 0.0167;
        f64[(baseOffset >> 3) + 26] = obliquiteDeg;
        f64[(baseOffset >> 3) + 27] = sunTrueLong;
        f64[(baseOffset >> 3) + 28] = soleilPv[0] - terrePv[0];
        f64[(baseOffset >> 3) + 29] = soleilPv[1] - terrePv[1];
        f64[(baseOffset >> 3) + 30] = soleilPv[2] - terrePv[2];
        f64[(baseOffset >> 3) + 31] = lunePv[0] - terrePv[0];
        f64[(baseOffset >> 3) + 32] = lunePv[1] - terrePv[1];
        f64[(baseOffset >> 3) + 33] = lunePv[2] - terrePv[2];
        f64[(baseOffset >> 3) + 34] = timestampSec;
        f64[(baseOffset >> 3) + 35] = deltaTSeconds;

        // Exécution du calcul optimisé via le contexte persistant
        Module._executerCalculOptime(wasmContextPtr, 0.1);

        // Lecture de la structure de sortie AstroResult (située juste après input dans la struct C++)
        // Taille de AstroInputParams = 296 octets -> offset de sortie en double (>> 3) ~ 37
        const outOffset = baseOffset + 296;

        resultatsAstres[nom.toLowerCase()] = {
            azim: f64[(outOffset >> 3) + 0],
            elevationApparente: f64[(outOffset >> 3) + 2],
            raDeg: f64[(outOffset >> 3) + 3],
            decDeg: f64[(outOffset >> 3) + 4],
            distanceAu: f64[(outOffset >> 3) + 5],
            airMass: f64[(outOffset >> 3) + 8],
            magnitude: f64[(outOffset >> 3) + 13],
            angularDiamArcsec: f64[(outOffset >> 3) + 19],
            illuminatedFraction: f64[(outOffset >> 3) + 21],
            visibiliteCode: i32[(outOffset >> 2) + 52]
        };
    });

    self.postMessage({
        type: 'RESULTS_COMPUTE',
        bodies: resultatsAstres,
        geoidOndulationM: parseFloat(geoidOndulationM.toFixed(2)),
        metrics: { gastDeg, obliquiteDeg, eqTempsMin, longSolaireDeg: sunTrueLong }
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
        evaluerChebyshevJS(seg.cx, nx),
        evaluerChebyshevJS(seg.cy, nx),
        evaluerChebyshevJS(seg.cz, nx), // Correction de la coquille evaluyerChebyshevJS_safe
        evaluerChebyshevJS(seg.cvx, nx),
        evaluerChebyshevJS(seg.cvy, nx),
        evaluerChebyshevJS(seg.cvz, nx)
    ];
}

function obtenirMagnitudeIntrinseque(nom) {
    const mags = { "SOLEIL": -26.74, "LUNE": -12.74, "MERCURE": -0.42, "VENUS": -4.40, "MARS": -1.52, "JUPITER": -2.70, "SATURNE": -0.27 };
    return mags[nom] || 0.0;
            }
