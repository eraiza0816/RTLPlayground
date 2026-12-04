#!/usr/bin/env python3
"""Trim the UI into a shape the firmware can serve.

The firmware serves one HTTP request at a time: the response is built in a
single shared buffer, so a browser that fetches the page and its script in
parallel gets one of them cut off (ERR_EMPTY_RESPONSE).  Each stored file
also has a 16-bit size, so a single page carrying the whole script no longer
fits.

So: the script is fetched by a small loader that waits for the page to finish
loading (no overlap with the page response), and the icon becomes a data URI
(no third request).  index.html and app.js stay separate and both stay well
below the 64 KiB limit.

Usage: inline_assets.py <html_min_dir>
"""
import base64
import pathlib
import re
import sys


def main(directory):
    d = pathlib.Path(directory)
    index = d / "index.html"
    app = d / "app.js"
    if not index.exists() or not app.exists():
        return 0

    html = index.read_text()
    tag = re.compile(r'<script[^>]*\bsrc=["\']?(?:\./)?/?app\.js["\']?[^>]*>\s*</script>',
                     re.IGNORECASE)
    if not tag.search(html):
        sys.stderr.write("inline_assets: no app.js script tag in index.html\n")
        return 1
    loader = ('<script>window.addEventListener("load",function(){'
              'var s=document.createElement("script");s.src="/app.js";'
              'document.body.appendChild(s);});</script>')
    html = tag.sub(lambda _m: loader, html, count=1)

    favicon = d / "favicon.ico"
    if favicon.exists() and "</head>" in html:
        icon = base64.b64encode(favicon.read_bytes()).decode("ascii")
        html = html.replace("</head>",
                            '<link rel="icon" href="data:image/x-icon;base64,' +
                            icon + '"></head>', 1)
        # The file stays in the image: httpd.c references the generated
        # FDATA_START_favicon_ico symbol, and the data URI means no browser
        # ever asks for it.

    index.write_text(html)

    # The login page needs its crypto before the first submit, and a
    # second request while the page response is still in flight can be
    # cut off.  Inline the script at build time and drop the file.
    login = d / "login.html"
    script = d / "login.js"
    if login.exists() and script.exists():
        page = login.read_text()
        tag = re.compile(r'<script[^>]*\bsrc=["\']?(?:\./)?/?login\.js["\']?[^>]*>\s*</script>',
                         re.IGNORECASE)
        code = script.read_text()
        page = tag.sub(lambda _m: "<script>" + code + "</script>", page, count=1)
        login.write_text(page)
        script.unlink()

    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1]))
