// Browser glue for campello_widgets on the web (src/web/). Linked with
// --js-library by web.cmake.

addToLibrary({
  $CW: {
    textCanvas: null,
    textContext: null,
    context2d: function () {
      if (!CW.textContext) {
        CW.textCanvas = new OffscreenCanvas(1, 1);
        CW.textContext = CW.textCanvas.getContext('2d', { willReadFrequently: true });
      }
      return CW.textContext;
    },
    // A canvas by selector: a popup's canvas (registered in
    // specialHTMLTargets, which emscripten's own lookups also check first)
    // or an element of this document.
    find: function (selector) {
      return specialHTMLTargets[selector] || document.querySelector(selector);
    },
    onPaste: function (e) {
      var text = (e.clipboardData && e.clipboardData.getData('text/plain')) || '';
      e.preventDefault();
      var len = lengthBytesUTF8(text) + 1;
      var ptr = _malloc(len);
      stringToUTF8(text, ptr, len);
      _cw_web_on_paste(ptr);
      _free(ptr);
    },
    popups: {},  // selector -> popup Window
  },
  $CW__deps: ['$specialHTMLTargets', 'malloc', 'free', 'cw_web_on_paste'],

  // Resizes the canvas backing store to its CSS box times devicePixelRatio.
  // Writes [width, height] (physical pixels), the ratio and the canvas's
  // viewport origin [left, top] (CSS pixels); returns 1 if the size changed.
  cw_web_sync_canvas__deps: ['$CW'],
  cw_web_sync_canvas: function (selectorPtr, outSizePtr, outDprPtr, outOriginPtr) {
    var canvas = CW.find(UTF8ToString(selectorPtr));
    if (!canvas) return 0;
    var view = canvas.ownerDocument.defaultView || window;  // a popup has its own ratio
    var dpr = view.devicePixelRatio || 1;
    var rect = canvas.getBoundingClientRect();
    var w = Math.max(1, Math.round(rect.width * dpr));
    var h = Math.max(1, Math.round(rect.height * dpr));
    var changed = canvas.width !== w || canvas.height !== h;
    if (changed) {
      canvas.width = w;
      canvas.height = h;
    }
    HEAP32[outSizePtr >> 2] = w;
    HEAP32[(outSizePtr >> 2) + 1] = h;
    HEAPF32[outDprPtr >> 2] = dpr;
    HEAPF32[outOriginPtr >> 2] = rect.left;
    HEAPF32[(outOriginPtr >> 2) + 1] = rect.top;
    return changed ? 1 : 0;
  },

  // The frame loop: requestAnimationFrame calling cw_web_frame(). If a frame
  // yields (an ASYNCIFY sleep in a blocking campello_gpu call), the next
  // frame is requested once it has finished, instead of the loop ending.
  cw_web_start_frame_loop__deps: ['cw_web_frame'],
  cw_web_start_frame_loop: function () {
    function tick() {
      _cw_web_frame();
#if ASYNCIFY == 1
      if (Asyncify.currData) {
        Asyncify.whenDone().then(function () { requestAnimationFrame(tick); });
        return;
      }
#endif
      requestAnimationFrame(tick);
    }
    requestAnimationFrame(tick);
  },

  // 1 if the canvas matching the selector is the topmost element at the
  // client point (so hover goes to a dialog canvas, not the one under it).
  cw_web_is_topmost_at__deps: ['$CW'],
  cw_web_is_topmost_at: function (selectorPtr, x, y) {
    var canvas = CW.find(UTF8ToString(selectorPtr));
    return canvas && canvas.ownerDocument.elementFromPoint(x, y) === canvas ? 1 : 0;
  },

  // --- Canvases opened by WindowController (src/web/platform_windowing.cpp).
  // A new, hidden <canvas id=...> of w x h CSS pixels. Placement: inside the
  // page's [data-cw-windows] element if there is one (the page lays it out),
  // otherwise floating (position: fixed) at (x, y), or cascaded when
  // hasPosition is 0. Dialogs (dialog = 1) float above everything, popups
  // (dialog = 2: menus, tooltips) above dialogs.
  cw_web_create_canvas: function (idPtr, titlePtr, w, h, hasPosition, x, y, dialog) {
    var canvas = document.createElement('canvas');
    canvas.id = UTF8ToString(idPtr);
    canvas.tabIndex = 0;
    canvas.className = dialog ? 'cw-window cw-dialog' : 'cw-window';
    canvas.setAttribute('aria-label', UTF8ToString(titlePtr));
    canvas.oncontextmenu = function (e) { e.preventDefault(); };
    var s = canvas.style;
    s.display = 'none';
    s.width = w + 'px';
    s.height = h + 'px';
    s.outline = 'none';
    var host = dialog ? null : document.querySelector('[data-cw-windows]');
    if (host) {
      host.appendChild(canvas);
    } else {
      CW.cascade = ((CW.cascade || 0) % 8) + 1;
      s.position = 'fixed';
      s.left = (hasPosition ? x : 24 + 32 * CW.cascade) + 'px';
      s.top = (hasPosition ? y : 24 + 32 * CW.cascade) + 'px';
      s.zIndex = dialog === 2 ? '1002' : (dialog ? '1001' : '1000');
      s.boxShadow = dialog === 2 ? '0 4px 16px rgba(0,0,0,0.3)' : '0 8px 32px rgba(0,0,0,0.25)';
      s.borderRadius = dialog === 2 ? '4px' : '8px';
      document.body.appendChild(canvas);
    }
  },
  cw_web_create_canvas__deps: ['$CW'],

  cw_web_remove_canvas__deps: ['$CW'],
  cw_web_remove_canvas: function (selectorPtr) {
    var canvas = CW.find(UTF8ToString(selectorPtr));
    if (canvas) canvas.remove();
  },

  // Shows the canvas; a floating dialog is centred on `parentPtr`'s canvas
  // (or the viewport) the first time.
  cw_web_show_canvas__deps: ['$CW'],
  cw_web_show_canvas: function (selectorPtr, parentPtr, centre) {
    var canvas = CW.find(UTF8ToString(selectorPtr));
    if (!canvas) return;
    canvas.style.display = 'block';
    if (centre && canvas.style.position === 'fixed') {
      var parent = parentPtr ? CW.find(UTF8ToString(parentPtr)) : null;
      var p = parent ? parent.getBoundingClientRect()
                     : { left: 0, top: 0, width: window.innerWidth, height: window.innerHeight };
      var r = canvas.getBoundingClientRect();
      canvas.style.left = Math.round(p.left + (p.width - r.width) / 2) + 'px';
      canvas.style.top = Math.round(p.top + (p.height - r.height) / 2) + 'px';
    }
    canvas.focus({ preventScroll: true });
  },

  cw_web_set_canvas_size__deps: ['$CW'],
  cw_web_set_canvas_size: function (selectorPtr, w, h) {
    var canvas = CW.find(UTF8ToString(selectorPtr));
    if (!canvas) return;
    canvas.style.width = w + 'px';
    canvas.style.height = h + 'px';
  },

  cw_web_set_canvas_title__deps: ['$CW'],
  cw_web_set_canvas_title: function (selectorPtr, titlePtr) {
    var canvas = CW.find(UTF8ToString(selectorPtr));
    if (canvas) canvas.setAttribute('aria-label', UTF8ToString(titlePtr));
  },

  // --- Popup windows (WindowOptions::web_popup, experimental). A same-origin
  // window.open() whose canvas is drawn with the opener's GPUDevice. The
  // canvas is registered as specialHTMLTargets[selector] and the popup's
  // root element as specialHTMLTargets[selector + '-window'], so emscripten's event
  // and canvas lookups (and WebGPU surface creation) find them. Returns 0 if
  // the browser blocked the popup.
  cw_web_open_popup__deps: ['$CW'],
  cw_web_open_popup: function (selectorPtr, titlePtr, w, h, hasPosition, x, y) {
    var selector = UTF8ToString(selectorPtr);
    var features = 'popup,width=' + w + ',height=' + h +
                   (hasPosition ? ',left=' + x + ',top=' + y : '');
    var win = window.open('', selector.replace(/[^a-zA-Z0-9_-]/g, '_'), features);
    if (!win) return 0;
    var doc = win.document;
    doc.title = UTF8ToString(titlePtr);
    var style = doc.createElement('style');
    style.textContent = 'html,body{margin:0;height:100%;overflow:hidden;background:#fff}' +
                        'canvas{display:block;width:100vw;height:100vh;outline:none}';
    doc.head.appendChild(style);
    var canvas = doc.createElement('canvas');
    canvas.tabIndex = 0;
    canvas.oncontextmenu = function (e) { e.preventDefault(); };
    doc.body.appendChild(canvas);
    doc.addEventListener('paste', CW.onPaste);
    specialHTMLTargets[selector] = canvas;
    // The popup's own events: its root element, not its Window, because
    // emscripten's mouse events read getBoundingClientRect() of the target.
    specialHTMLTargets[selector + '-window'] = doc.documentElement;
    CW.popups[selector] = win;
    return 1;
  },

  // 1 once the user (or the browser) has closed the popup.
  cw_web_popup_closed__deps: ['$CW'],
  cw_web_popup_closed: function (selectorPtr) {
    var win = CW.popups[UTF8ToString(selectorPtr)];
    return !win || win.closed ? 1 : 0;
  },

  cw_web_close_popup__deps: ['$CW'],
  cw_web_close_popup: function (selectorPtr) {
    var selector = UTF8ToString(selectorPtr);
    var win = CW.popups[selector];
    delete CW.popups[selector];
    delete specialHTMLTargets[selector];
    delete specialHTMLTargets[selector + '-window'];
    if (win && !win.closed) win.close();
  },

  cw_web_popup_command__deps: ['$CW'],
  // 0 = focus, 1 = set title (str), 2 = resize content to (w, h).
  cw_web_popup_command: function (selectorPtr, command, strPtr, w, h) {
    var win = CW.popups[UTF8ToString(selectorPtr)];
    if (!win || win.closed) return;
    if (command === 0) win.focus();
    else if (command === 1) win.document.title = UTF8ToString(strPtr);
    else if (command === 2) win.resizeBy(w - win.innerWidth, h - win.innerHeight);
  },

  cw_web_set_title: function (titlePtr) {
    document.title = UTF8ToString(titlePtr);
  },

  cw_web_set_cursor__deps: ['$CW'],
  cw_web_set_cursor: function (selectorPtr, cursorPtr) {
    var canvas = CW.find(UTF8ToString(selectorPtr));
    if (canvas) canvas.style.cursor = UTF8ToString(cursorPtr);
  },

  cw_web_install_paste_listener__deps: ['$CW'],
  cw_web_install_paste_listener: function () {
    document.addEventListener('paste', CW.onPaste);
  },

  cw_web_prefers_dark: function () {
    return window.matchMedia && window.matchMedia('(prefers-color-scheme: dark)').matches ? 1 : 0;
  },

  // Registered fonts (src/ui/font_registry.cpp): each face a FontFace named
  // "cw-face-<id>", weight and style normal, so the browser never
  // synthesizes. Returns 1 loaded, 0 loading, -1 failed.
  $CWFonts: { faces: {} },
  cw_web_font_add__deps: ['$CWFonts'],
  cw_web_font_add: function (id, dataPtr, size) {
    var set = (typeof document !== 'undefined' && document.fonts) ? document.fonts
            : (typeof self !== 'undefined' && self.fonts) ? self.fonts : null;
    // No browser text here (Node, where the unit tests run): the registry
    // alone is all there is to do, so the face counts as loaded.
    if (typeof FontFace === 'undefined' || !set) return 1;
    var bytes = HEAPU8.slice(dataPtr, dataPtr + size);
    var face;
    try {
      face = new FontFace('cw-face-' + id, bytes.buffer, { weight: '400', style: 'normal' });
    } catch (e) {
      return -1;
    }
    var entry = { face: face, status: 0 };
    CWFonts.faces[id] = entry;
    set.add(face);
    if (face.status === 'loaded') { entry.status = 1; return 1; }
    face.load().then(function () { entry.status = 1; }, function () { entry.status = -1; });
    return face.status === 'error' ? -1 : 0;
  },
  cw_web_font_status__deps: ['$CWFonts'],
  cw_web_font_status: function (id) {
    var entry = CWFonts.faces[id];
    return entry ? entry.status : -1;
  },

  // Text: Canvas2D measureText. Writes [advance, ascent, descent].
  cw_web_text_measure__deps: ['$CW'],
  cw_web_text_measure: function (textPtr, fontPtr, outPtr) {
    var ctx = CW.context2d();
    ctx.font = UTF8ToString(fontPtr);
    if ('letterSpacing' in ctx) ctx.letterSpacing = '0px';
    var m = ctx.measureText(UTF8ToString(textPtr));
    var i = outPtr >> 2;
    HEAPF32[i] = m.width;
    HEAPF32[i + 1] = m.fontBoundingBoxAscent;
    HEAPF32[i + 2] = m.fontBoundingBoxDescent;
  },

  // Draws the text with its baseline at `baseline` into a w x h bitmap and
  // writes it as premultiplied BGRA8 to outPtr. `letterSpacing` px after
  // every code point; `strokeWidth` > 0: synthetic bold, stroked as well as
  // filled.
  cw_web_text_rasterize__deps: ['$CW'],
  cw_web_text_rasterize: function (textPtr, fontPtr, r, g, b, a, w, h, baseline, letterSpacing, strokeWidth, outPtr) {
    var ctx = CW.context2d();
    if (CW.textCanvas.width < w) CW.textCanvas.width = w;
    if (CW.textCanvas.height < h) CW.textCanvas.height = h;
    ctx.clearRect(0, 0, w, h);
    ctx.font = UTF8ToString(fontPtr);
    ctx.textBaseline = 'alphabetic';
    ctx.textAlign = 'left';
    var colour = 'rgba(' + Math.round(r * 255) + ',' + Math.round(g * 255) + ',' +
                 Math.round(b * 255) + ',' + a + ')';
    ctx.fillStyle = colour;
    ctx.strokeStyle = colour;
    ctx.lineWidth = strokeWidth;
    ctx.lineJoin = 'miter';
    var text = UTF8ToString(textPtr);
    var draw = function (s, x) {
      ctx.fillText(s, x, baseline);
      if (strokeWidth > 0) ctx.strokeText(s, x, baseline);
    };
    if (letterSpacing === 0) {
      if ('letterSpacing' in ctx) ctx.letterSpacing = '0px';
      draw(text, 0);
    } else if ('letterSpacing' in ctx) {
      ctx.letterSpacing = letterSpacing + 'px';
      draw(text, 0);
      ctx.letterSpacing = '0px';
    } else {
      // No canvas letterSpacing: one code point at a time.
      var x = 0;
      for (var ch of text) {
        draw(ch, x);
        x += ctx.measureText(ch).width + letterSpacing;
      }
    }
    var src = ctx.getImageData(0, 0, w, h).data;
    var n = w * h * 4;
    for (var p = 0; p < n; p += 4) {
      var alpha = src[p + 3];
      var k = alpha / 255;
      HEAPU8[outPtr + p] = Math.round(src[p + 2] * k);
      HEAPU8[outPtr + p + 1] = Math.round(src[p + 1] * k);
      HEAPU8[outPtr + p + 2] = Math.round(src[p] * k);
      HEAPU8[outPtr + p + 3] = alpha;
    }
  },

  // VideoPlayerController (src/web/video_player_controller.cpp): one hidden
  // <video> per controller. Frames reach the GPU through campello_gpu's
  // webImageSource (copyExternalImageToTexture), never through wasm memory.
  $CWVideo: { next: 1, players: {} },

  cw_web_video_open__deps: ['$CWVideo'],
  cw_web_video_open: function (urlPtr) {
    var v = document.createElement('video');
    v.muted = true;          // no audio in this player; also lets play() autostart
    v.playsInline = true;
    v.preload = 'auto';
    v.crossOrigin = 'anonymous';  // a cross-origin source must allow CORS to be copied
    // In the document and (barely) visible: browsers may stop decoding a
    // video that isn't, and requestVideoFrameCallback() needs presentation.
    v.style.cssText = 'position:fixed;left:0;top:0;width:2px;height:2px;opacity:0.01;pointer-events:none;';
    var p = { video: v, frames: 0, failed: false, ended: false, open: true };
    v.addEventListener('error', function () { p.failed = true; });
    v.addEventListener('ended', function () { p.ended = true; });
    if (v.requestVideoFrameCallback) {
      var onFrame = function () { p.frames++; if (p.open) v.requestVideoFrameCallback(onFrame); };
      v.requestVideoFrameCallback(onFrame);
    } else {
      v.addEventListener('timeupdate', function () { p.frames++; });
    }
    v.src = UTF8ToString(urlPtr);
    document.body.appendChild(v);
    var id = CWVideo.next++;
    CWVideo.players[id] = p;
    return id;
  },

  // out (8 doubles): ready, duration ms, position ms, frames presented,
  // width, height, ended (reported once), failed.
  cw_web_video_state__deps: ['$CWVideo'],
  cw_web_video_state: function (id, out) {
    var p = CWVideo.players[id];
    var o = out >> 3;
    if (!p) { HEAPF64.fill(0, o, o + 8); HEAPF64[o + 7] = 1; return; }
    var v = p.video;
    HEAPF64[o] = (v.readyState >= 2 && v.videoWidth > 0) ? 1 : 0;
    HEAPF64[o + 1] = isFinite(v.duration) ? v.duration * 1000 : 0;
    HEAPF64[o + 2] = v.currentTime * 1000;
    HEAPF64[o + 3] = p.frames;
    HEAPF64[o + 4] = v.videoWidth;
    HEAPF64[o + 5] = v.videoHeight;
    HEAPF64[o + 6] = p.ended ? 1 : 0;
    HEAPF64[o + 7] = p.failed ? 1 : 0;
    p.ended = false;
  },

  cw_web_video_play__deps: ['$CWVideo'],
  cw_web_video_play: function (id) {
    var p = CWVideo.players[id];
    if (p) p.video.play().catch(function (e) { console.warn('VideoPlayerController: play() failed:', e); });
  },

  cw_web_video_pause__deps: ['$CWVideo'],
  cw_web_video_pause: function (id) {
    var p = CWVideo.players[id];
    if (p) p.video.pause();
  },

  cw_web_video_seek__deps: ['$CWVideo'],
  cw_web_video_seek: function (id, ms) {
    var p = CWVideo.players[id];
    if (p) p.video.currentTime = ms / 1000;
  },

  cw_web_video_close__deps: ['$CWVideo'],
  cw_web_video_close: function (id) {
    var p = CWVideo.players[id];
    if (!p) return;
    p.open = false;
    p.video.pause();
    p.video.removeAttribute('src');
    p.video.load();
    p.video.remove();
    delete CWVideo.players[id];
  },

  // A campello_gpu webImageSource handle for the current frame, or 0.
  cw_web_video_import__deps: ['$CWVideo'],
  cw_web_video_import: function (id) {
    var p = CWVideo.players[id];
    if (!p || p.video.readyState < 2 || !Module['campelloGpu']) return 0;
    return Module['campelloGpu']['importExternalImage'](p.video);
  },
});
