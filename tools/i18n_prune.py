#!/usr/bin/env python3
"""Drop translations the product does not ship.

The WebUI carries the same key set in several languages.  Only English and
Japanese are maintained, so the rest is dead weight in the image: this removes
the unused blocks from the LANG object in app.js and the matching entries from
the language selector in index.html.

Usage:
    i18n_prune.py app.js [index.html] [--keep en,ja]

The file is rewritten in place.  Running it twice changes nothing.
"""
import re
import sys

DEFAULT_KEEP = ("en", "ja")


def skip_string(src, i):
    """Return the index just past the string literal that starts at i."""
    quote = src[i]
    i += 1
    while i < len(src):
        c = src[i]
        if c == "\\":
            i += 2
            continue
        if c == quote:
            return i + 1
        i += 1
    return i


def find_close(src, i):
    """Return the index of the brace matching the '{' at i."""
    depth = 0
    while i < len(src):
        c = src[i]
        if c in "\"'`":
            i = skip_string(src, i)
            continue
        if c == "/" and src.startswith("//", i):
            i = src.find("\n", i)
            if i < 0:
                return -1
            continue
        if c == "/" and src.startswith("/*", i):
            i = src.find("*/", i)
            if i < 0:
                return -1
            i += 2
            continue
        if c == "{":
            depth += 1
        elif c == "}":
            depth -= 1
            if depth == 0:
                return i
        i += 1
    return -1


def prune_lang(src, keep):
    """Remove every LANG member whose key is not in keep."""
    m = re.search(r"\bLANG\s*=\s*\{", src)
    if not m:
        raise SystemExit("i18n_prune: LANG object not found")
    obj_open = m.end() - 1
    obj_close = find_close(src, obj_open)
    if obj_close < 0:
        raise SystemExit("i18n_prune: unbalanced LANG object")

    body = src[obj_open + 1:obj_close]
    drops = []
    i = 0
    while i < len(body):
        c = body[i]
        if c in "\"'`":
            i = skip_string(body, i)
            continue
        if c in " \t\r\n,":
            i += 1
            continue
        key = re.match(r"([A-Za-z_$][\w$]*)\s*:\s*\{", body[i:])
        if not key:
            i += 1
            continue
        block_start = i
        block_close = find_close(body, i + key.end() - 1)
        if block_close < 0:
            raise SystemExit("i18n_prune: unbalanced language block")
        end = block_close + 1
        if end < len(body) and body[end] == ",":
            end += 1
        if key.group(1) not in keep:
            drops.append((block_start, end))
        i = end

    for start, end in reversed(drops):
        body = body[:start] + body[end:]

    out = src[:obj_open + 1] + body + src[obj_close:]
    return out, len(drops)


def prune_lang_select(src, keep):
    """Drop the <option> entries of the language selector only.

    Scoped to the langSel element on purpose: other selects (the theme one)
    also use short alphabetic values and must not be touched.
    """
    head = re.search(r'<select[^>]*\bid\s*=\s*["\']?langSel["\']?[^>]*>',
                     src, re.IGNORECASE)
    if not head:
        return src
    start = head.end()
    end = src.find("</select>", start)
    if end < 0:
        return src

    option = re.compile(
        r'\s*<option[^>]*\bvalue\s*=\s*["\']([a-zA-Z-]{2,5})["\'][^>]*>[^<]*</option>',
        re.IGNORECASE)

    def repl(m):
        return m.group(0) if m.group(1) in keep else ""

    block = option.sub(repl, src[start:end])
    return src[:start] + block + src[end:]


def main(argv):
    keep = DEFAULT_KEEP
    files = []
    i = 0
    while i < len(argv):
        a = argv[i]
        if a == "--keep" and i + 1 < len(argv):
            keep = tuple(x.strip() for x in argv[i + 1].split(",") if x.strip())
            i += 2
            continue
        files.append(a)
        i += 1
    if not files:
        raise SystemExit(__doc__)

    app_js = files[0]
    with open(app_js, encoding="utf-8") as f:
        src = f.read()
    before = len(src.encode("utf-8"))
    out, dropped = prune_lang(src, keep)
    with open(app_js, "w", encoding="utf-8") as f:
        f.write(out)
    after = len(out.encode("utf-8"))

    print("i18n_prune: dropped %d languages from %s (%d -> %d bytes)" %
          (dropped, app_js, before, after))

    if len(files) > 1:
        page = files[1]
        with open(page, encoding="utf-8") as f:
            html = f.read()
        pruned = prune_lang_select(html, keep)
        if pruned != html:
            with open(page, "w", encoding="utf-8") as f:
                f.write(pruned)
            print("i18n_prune: pruned the language selector in %s" % page)

    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
