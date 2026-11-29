#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
# A static server for this folder that never lets the browser cache (a rebuilt dist/kreisel.js is seen at once).
# /catalog/ is the plugin catalog built on this machine (the Library page's local source): FUNE_CATALOG=DIR, else the plugins
# submodule's catalog/ (extern/fune-plugins: python3 tools/catalog.py --fune . --key ... --dev-key-file, run there).
import functools
import http.server
import os
import sys

here = os.path.dirname(os.path.abspath(__file__))   # (served from here, wherever it is run)
catalog = os.path.abspath(os.environ.get("FUNE_CATALOG") or os.path.join(here, "../../extern/fune-plugins/catalog"))


class NoCache(http.server.SimpleHTTPRequestHandler):
    def translate_path(self, path):
        p = path.split("?", 1)[0].split("#", 1)[0]
        if p == "/catalog" or p.startswith("/catalog/"):
            rel = os.path.normpath(p[len("/catalog"):].lstrip("/") or ".")
            if rel.startswith(".."):
                return os.path.join(catalog, "_")
            return os.path.join(catalog, rel)
        return super().translate_path(path)

    def end_headers(self):
        self.send_header("Cache-Control", "no-store")
        super().end_headers()


port = int(sys.argv[1]) if len(sys.argv) > 1 else 8123
http.server.ThreadingHTTPServer(("", port), functools.partial(NoCache, directory=here)).serve_forever()
