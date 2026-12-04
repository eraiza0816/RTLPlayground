/* ChaCha20-Poly1305 for the pre-shared-key login (RFC 8439).
 *
 * The switch authenticates a PSK login by decrypting a fixed 12-byte
 * challenge; the browser has to build that packet.  WebCrypto has no
 * ChaCha20-Poly1305, so the two primitives are implemented here.  Only
 * the login path uses this file; the session itself stays plain HTTP.
 */
(function (root) {
    "use strict";

    function rotl(v, n) {
        return (v << n) | (v >>> (32 - n));
    }

    function quarter(x, a, b, c, d) {
        x[a] = (x[a] + x[b]) | 0;
        x[d] ^= x[a]; x[d] = rotl(x[d], 16);
        x[c] = (x[c] + x[d]) | 0;
        x[b] ^= x[c]; x[b] = rotl(x[b], 12);
        x[a] = (x[a] + x[b]) | 0;
        x[d] ^= x[a]; x[d] = rotl(x[d], 8);
        x[c] = (x[c] + x[d]) | 0;
        x[b] ^= x[c]; x[b] = rotl(x[b], 7);
    }

    /* One 64-byte ChaCha20 block at `counter` into out[off..off+63]. */
    function block(key, nonce, counter, out, off) {
        var s = new Uint32Array(16), x = new Uint32Array(16), i, r;
        s[0] = 0x61707865; s[1] = 0x3320646e;
        s[2] = 0x79622d32; s[3] = 0x6b206574;
        for (i = 0; i < 8; i++)
            s[4 + i] = key[i * 4] | (key[i * 4 + 1] << 8) |
                       (key[i * 4 + 2] << 16) | (key[i * 4 + 3] << 24);
        s[12] = counter | 0;
        for (i = 0; i < 3; i++)
            s[13 + i] = nonce[i * 4] | (nonce[i * 4 + 1] << 8) |
                        (nonce[i * 4 + 2] << 16) | (nonce[i * 4 + 3] << 24);
        x.set(s);
        for (r = 0; r < 10; r++) {
            quarter(x, 0, 4, 8, 12); quarter(x, 1, 5, 9, 13);
            quarter(x, 2, 6, 10, 14); quarter(x, 3, 7, 11, 15);
            quarter(x, 0, 5, 10, 15); quarter(x, 1, 6, 11, 12);
            quarter(x, 2, 7, 8, 13); quarter(x, 3, 4, 9, 14);
        }
        for (i = 0; i < 16; i++) {
            var v = (x[i] + s[i]) | 0;
            out[off + i * 4] = v & 255;
            out[off + i * 4 + 1] = (v >>> 8) & 255;
            out[off + i * 4 + 2] = (v >>> 16) & 255;
            out[off + i * 4 + 3] = (v >>> 24) & 255;
        }
    }

    /* Poly1305 over msg with a 32-byte key.  BigInt keeps the 130-bit
     * accumulator exact; the login MAC covers a handful of bytes. */
    function poly1305(msg, key) {
        var i, off, n, v, acc = 0n, r = 0n, s = 0n;
        var p = (1n << 130n) - 5n;
        for (i = 15; i >= 0; i--)
            r = (r << 8n) | BigInt(key[i]);
        r &= 0x0ffffffc0ffffffc0ffffffc0fffffffn;
        for (i = 15; i >= 0; i--)
            s = (s << 8n) | BigInt(key[16 + i]);
        for (off = 0; off < msg.length; off += 16) {
            n = 0n;
            v = Math.min(16, msg.length - off);
            for (i = v - 1; i >= 0; i--)
                n = (n << 8n) | BigInt(msg[off + i]);
            n += 1n << BigInt(8 * v);
            acc = ((acc + n) * r) % p;
        }
        acc = (acc + s) & ((1n << 128n) - 1n);
        var tag = new Uint8Array(16);
        for (i = 0; i < 16; i++) {
            tag[i] = Number(acc & 255n);
            acc >>= 8n;
        }
        return tag;
    }

    /* AEAD_CHACHA20_POLY1305 with empty associated data. */
    function seal(key, nonce, plain) {
        var polyKey = new Uint8Array(64), stream = new Uint8Array(64);
        var ct = new Uint8Array(plain.length);
        var i, off, ctr;
        block(key, nonce, 0, polyKey, 0);
        for (off = 0, ctr = 1; off < plain.length; off += 64, ctr++) {
            block(key, nonce, ctr, stream, 0);
            for (i = 0; i < 64 && off + i < plain.length; i++)
                ct[off + i] = plain[off + i] ^ stream[i];
        }
        var pad = (16 - (ct.length % 16)) % 16;
        var mac = new Uint8Array(ct.length + pad + 16);
        mac.set(ct, 0);
        var o = ct.length + pad;
        for (i = 0; i < 8; i++) {
            mac[o + i] = 0; /* associated-data length is zero */
            mac[o + 8 + i] = Math.floor(ct.length / Math.pow(2, 8 * i)) & 255;
        }
        var tag = poly1305(mac, polyKey.subarray(0, 32));
        var out = new Uint8Array(nonce.length + ct.length + tag.length);
        out.set(nonce, 0);
        out.set(ct, nonce.length);
        out.set(tag, nonce.length + ct.length);
        return out;
    }

    function fromHex(h) {
        var b = new Uint8Array(h.length / 2);
        for (var i = 0; i < b.length; i++)
            b[i] = parseInt(h.substr(i * 2, 2), 16);
        return b;
    }

    function toHex(b) {
        var s = "";
        for (var i = 0; i < b.length; i++)
            s += ("0" + b[i].toString(16)).slice(-2);
        return s;
    }

    /* enc=<hex(nonce || ciphertext || tag)> for the fixed challenge. */
    function packet(hexKey) {
        var challenge = [0x52, 0x54, 0x4c, 0x50, 0x2d, 0x4c,
                         0x4f, 0x47, 0x49, 0x4e, 0x2d, 0x31];
        var nonce = new Uint8Array(12);
        root.crypto.getRandomValues(nonce);
        return toHex(seal(fromHex(hexKey), nonce, new Uint8Array(challenge)));
    }

    function sealHex(hexKey, hexNonce, hexPlain) {
        return toHex(seal(fromHex(hexKey), fromHex(hexNonce), fromHex(hexPlain)));
    }

    root.rtlPsk = { packet: packet, sealHex: sealHex };
    if (typeof module !== "undefined" && module.exports)
        module.exports = { packet: packet, sealHex: sealHex };
})(typeof globalThis !== "undefined" ? globalThis : this);
