#!/usr/bin/env python3
"""Fold the UI's separate assets into index.html.

The firmware serves one HTTP request at a time: the response is built in a
single shared buffer, so a browser that fetches the page and its script in
parallel gets one of them cut off (ERR_EMPTY_RESPONSE).  Inlining the script
and the icon leaves a single request per page load, and a single resource
cannot race with itself.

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

    js = app.read_text()
    # An accidental </script> inside a string would end the block early.
    js = js.replace("</script", "<\\/script")

    html = index.read_text()
    tag = re.compile(r'<script[^>]*\bsrc=["\']?(?:\./)?/?app\.js["\']?[^>]*>\s*</script>',
                     re.IGNORECASE)
    if not tag.search(html):
        sys.stderr.write("inline_assets: no app.js script tag in index.html\n")
        return 1
    html = tag.sub(lambda _m: "<script>" + js + "</script>", html, count=1)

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
    app.unlink()
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1]))
