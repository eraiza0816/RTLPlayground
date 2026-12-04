#!/usr/bin/env python3
"""Remove UI themes the product does not ship.

Only the plain light/dark themes remain.  The Selenized variants cost CSS
rules, selector entries, a JavaScript branch and three translation keys in
every language; this drops all of them at build time.

Usage:
    ui_prune.py app.js index.html

Both files are rewritten in place.  Running it twice changes nothing.
"""
import re
import sys

# theme ids as used by data-theme, the selector and the applyTheme() branch
THEMES = ("auto-sel", "sel-light", "sel-dark")
I18N_KEYS = ("th_auto_sel", "th_sel_light", "th_sel_dark")

STRING = r'"(?:[^"\\]|\\.)*"'


def drop_css_rules(html, themes):
    """Remove `:root[data-theme="<theme>"]{...}` blocks (any quote style)."""
    removed = 0
    for theme in themes:
        pattern = re.compile(
            r'[ \t]*:root\[data-theme\s*=\s*["\']?' + re.escape(theme) +
            r'["\']?\]\s*\{')
        while True:
            m = pattern.search(html)
            if not m:
                break
            i = html.find("{", m.end() - 1)
            depth = 0
            while i < len(html):
                if html[i] == "{":
                    depth += 1
                elif html[i] == "}":
                    depth -= 1
                    if depth == 0:
                        break
                i += 1
            html = html[:m.start()] + html[i + 1:]
            removed += 1
    return html, removed


def drop_options(html, values):
    """Remove <option value="<value>" ...>...</option> entries."""
    removed = 0
    for value in values:
        pattern = re.compile(
            r'[ \t]*<option[^>]*\bvalue\s*=\s*["\']' + re.escape(value) +
            r'["\'][^>]*>[^<]*</option>', re.IGNORECASE)
        html, n = pattern.subn("", html)
        removed += n
    return html, removed


def drop_js_branch(js):
    """Remove the `if (pref === "auto-sel") th = ...;` statement."""
    pattern = re.compile(
        r'\s*if\s*\(\s*pref\s*===\s*"auto-sel"\s*\)[^;]*;')
    return pattern.subn("", js)


def drop_i18n_keys(js, keys):
    """Remove `key:"value",` entries from every language object."""
    removed = 0
    for key in keys:
        pattern = re.compile(r'\s*\b' + re.escape(key) + r'\s*:\s*' + STRING +
                             r'\s*,?')
        js, n = pattern.subn("", js)
        removed += n
    return js, removed


def main(argv):
    if len(argv) < 2:
        raise SystemExit(__doc__)
    app_js, index_html = argv[0], argv[1]

    with open(app_js, encoding="utf-8") as f:
        js = f.read()
    before = len(js.encode("utf-8"))
    js, branch = drop_js_branch(js)
    js, keys = drop_i18n_keys(js, I18N_KEYS)
    with open(app_js, "w", encoding="utf-8") as f:
        f.write(js)
    after = len(js.encode("utf-8"))

    with open(index_html, encoding="utf-8") as f:
        html = f.read()
    page_before = len(html.encode("utf-8"))
    html, css = drop_css_rules(html, THEMES)
    html, options = drop_options(html, THEMES)
    html, page_branch = drop_js_branch(html)
    with open(index_html, "w", encoding="utf-8") as f:
        f.write(html)
    page_after = len(html.encode("utf-8"))

    print("ui_prune: app.js -%d bytes (branch %d, i18n keys %d), "
          "index.html -%d bytes (css %d, options %d, branch %d)" %
          (before - after, branch, keys,
           page_before - page_after, css, options, page_branch))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
