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
    const sPtr = Module._malloc(count * 8);
    Module.HEAP32.set(egm.nArr, nPtr >> 2);
    Module.HEAP32.set(egm.mArr, mPtr >> 2);
    Module.HEAPF64.set(egm.cArr, cPtr >> 3);
    Module.HEAPF64.set(egm.sArr, sPtr >> 3);
    Module._chargerCoefficientsEGM(nPtr, mPtr, cPtr, sPtr, count);
    Module._free(nPtr); Module._free(mPtr); Module._free(cPtr); Module._free(sPtr);
}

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

    self.postMessage({
        type: 'RESULTS_COMPUTE',
        bodies: {},
        geoidOndulationM: parseFloat(geoidOndulationM.toFixed(2)),
        metrics: { gastDeg, obliquiteDeg, eqTempsMin, longSolaireDeg: sunTrueLong }
    });
            }
