// Сначала сеть (чтобы приходили обновления), без интернета берём из кэша.
const CACHE = 'gidro-v1';
const FILES = ['./', 'manifest.webmanifest', 'icon-180.png', 'icon-512.png'];

self.addEventListener('install', e => {
  e.waitUntil(caches.open(CACHE).then(c => c.addAll(FILES)));
});

self.addEventListener('fetch', e => {
  if (e.request.method !== 'GET') return;
  e.respondWith(
    fetch(e.request).then(res => {
      if (res.ok) {
        const copy = res.clone();
        e.waitUntil(caches.open(CACHE).then(c => c.put(e.request, copy)));
      }
      return res;
    }).catch(async () =>
      (await caches.match(e.request, { ignoreSearch: true })) ||
      (e.request.mode === 'navigate' ? caches.match('./') : Response.error()))
  );
});
