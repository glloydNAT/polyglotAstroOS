mergeInto(LibraryManager.library, {
    console_write: function(opaque, buf, len) {
        var bytes = HEAPU8.subarray(buf, buf + len);
        if (typeof window !== "undefined" && window.__polyglotConsoleWrite) {
            window.__polyglotConsoleWrite(bytes);
        }
    },

    console_get_size: function(pw, ph) {
        var w = 80, h = 24;
        if (typeof window !== "undefined" && window.__polyglotConsoleSize) {
            var r = window.__polyglotConsoleSize();
            w = r[0];
            h = r[1];
        }
        HEAPU32[pw >> 2] = w;
        HEAPU32[ph >> 2] = h;
    },

    fb_refresh: function(opaque, data, x, y, w, h, stride) {
        if (typeof window !== "undefined" && window.__polyglotFBRefresh) {
            window.__polyglotFBRefresh(HEAPU32, HEAPU8, data, x, y, w, h, stride);
        }
    },
});
