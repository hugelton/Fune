// SPDX-License-Identifier: MPL-2.0
// Fune's web app offline: the page and its modules kept on the first visit. Online, the network answers first (and the cache is
// refreshed); offline, the cache. The version is the build's (dist/version.js, a hash of what is served: build.sh): a new build
// changes this file's imported script, so the browser installs the new worker, which keeps its own cache and drops the old ones.
// The songs are not here: they are in localStorage, which no cache version touches.
importScripts('dist/version.js');
const VERSION = 'fune-' + self.FUNE_VERSION;
const FILES = ['app.html', 'manifest.webmanifest', 'icon.svg', 'icon-180.png', 'icon-192.png', 'icon-512.png',
               'dist/kreisel.js', 'dist/kreisel_audio.js', 'fm1_plugins_sheet.js', 'fm1_plugins.js', 'fune_library.js', 'transfer/transfer.js'];
self.addEventListener('install', e => {
  e.waitUntil(caches.open(VERSION).then(c => c.addAll(FILES.map(f => new Request(f, { cache: 'reload' })))).then(() => self.skipWaiting()));
});
self.addEventListener('activate', e => {
  e.waitUntil(caches.keys().then(ks => Promise.all(ks.filter(k => k.startsWith('fune-') && k !== VERSION).map(k => caches.delete(k)))).then(() => self.clients.claim()));
});
self.addEventListener('fetch', e => {
  const u = new URL(e.request.url);
  if (e.request.method !== 'GET' || u.origin !== location.origin) return;
  const key = u.pathname.endsWith('/') ? 'app.html' : e.request;   // (the folder's address is the app page)
  // (asked again of the server each time: a site may let the browser keep these files for hours, and the worker would serve a
  // stale module; an unchanged file costs a 304)
  e.respondWith(fetch(e.request.url, { cache: 'no-cache', credentials: 'same-origin' }).then(r => {
    if (r.ok && r.status === 200) { const copy = r.clone(); caches.open(VERSION).then(c => c.put(key, copy)); }
    return r;
  }).catch(() => caches.match(key, { ignoreSearch: true }).then(r => r || caches.match('app.html'))));
});
