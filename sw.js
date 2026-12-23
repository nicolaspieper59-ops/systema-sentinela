const CACHE_NAME = 'sentinela-cache-v19.56';
const ASSETS_TO_CACHE = [
    './',
    './index.html',
    './worker.js',
    './wasm_astronomie.js',
    './wasm_astronomie.wasm',
    './WMM2025.COF',
    './flux_live.json',
    './three.min.js',
    './manifest.json',
    './textures/earth_atmos_2048.jpg',
    './textures/earth_normal_2048.jpg',
    './textures/earth_specular_2048.jpg'
];

self.addEventListener('install', (event) => {
    event.waitUntil(
        caches.open(CACHE_NAME).then((cache) => cache.addAll(ASSETS_TO_CACHE))
    );
    self.skipWaiting();
});

self.addEventListener('activate', (event) => {
    event.waitUntil(
        caches.keys().then((keys) => Promise.all(
            keys.filter((key) => key !== CACHE_NAME).map((key) => caches.delete(key))
        )).then(() => self.clients.claim())
    );
});

self.addEventListener('fetch', (event) => {
    const url = new URL(event.request.url);

    if (url.pathname === '/flux_live.json' || url.pathname.endsWith('/flux_live.json')) {
        const cacheKey = new Request(`${url.origin}${url.pathname}`);
        event.respondWith(
            fetch(event.request).then((networkResponse) => {
                if (!networkResponse.ok) return networkResponse;
                return caches.open(CACHE_NAME)
                    .then((cache) => cache.put(cacheKey, networkResponse.clone()))
                    .then(() => networkResponse);
            }, async (networkError) => {
                const cachedResponse = await caches.match(cacheKey);
                if (cachedResponse) return cachedResponse;
                throw networkError;
            })
        );
        return;
    }

    // 1. Stratégie network-first pour le HTML et la racine
    if (url.pathname.endsWith('.html') || url.pathname.endsWith('/') || url.pathname === self.registration.scope) {
        event.respondWith(
            fetch(event.request)
                .then((networkResponse) => caches.open(CACHE_NAME).then((cache) => {
                    cache.put(event.request, networkResponse.clone());
                    return networkResponse;
                }))
                .catch(() => caches.match(event.request))
        );
        return;
    }

    // 2. Stratégie stale-while-revalidate pour les actifs statiques et données
    event.respondWith(
        caches.match(event.request).then((cachedResponse) => {
            if (cachedResponse) {
                fetch(event.request).then((networkResponse) => {
                    if (networkResponse && networkResponse.status === 200) {
                        caches.open(CACHE_NAME).then((cache) => {
                            cache.put(event.request, networkResponse);
                        });
                    }
                }).catch(() => {});
                return cachedResponse;
            }
            return fetch(event.request);
        })
    );
});
