/* Shared code of the dashboard pages: API calls, live updates (server-sent events), the match clock,
   formatting, and the symbols (flat drawings in the style of the rule book's field plan). */
'use strict';

const ER = (() => {
  const $ = (sel, root = document) => root.querySelector(sel);
  const $$ = (sel, root = document) => Array.from(root.querySelectorAll(sel));
  const esc = s => String(s ?? '').replace(/[&<>"']/g, c => ({'&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;'}[c]));

  // ---- messages ----
  function toast(msg, ok = false, ms = 4000) {
    let box = $('#toast');
    if (!box) { box = document.createElement('div'); box.id = 'toast'; box.setAttribute('role', 'status'); document.body.append(box); }
    const d = document.createElement('div');
    d.textContent = msg;
    if (ok) d.className = 'ok';
    box.append(d);
    setTimeout(() => d.remove(), ms);
  }

  // ---- texts a page can translate (ER.messages = {...}) ----
  const messages = {noAnswer: 'The Pi did not answer ({method} {path})', error: 'Error {status}'};
  const msg = (key, vars = {}) => messages[key].replace(/\{(\w+)\}/g, (_, k) => vars[k] ?? '');

  // ---- API ----
  async function api(method, path, body, quiet = false) {
    let r, j;
    try {
      r = await fetch(path, {method, headers: {'Content-Type': 'application/json'},
                             body: body === undefined ? undefined : JSON.stringify(body)});
      j = await r.json();
    } catch (e) {
      if (!quiet) toast(msg('noAnswer', {method, path}));
      throw e;
    }
    if (!r.ok) {
      if (!quiet) toast(j.error || msg('error', {status: r.status}));
      throw new Error(j.error || r.status);
    }
    return j;
  }

  // ---- live updates: one event stream per page, reconnects by itself ----
  function live(topics, handlers, onState) {
    let es = null, retry = null;
    const open = () => {
      es = new EventSource('/api/events' + (topics ? '?topics=' + topics.join(',') : ''));
      for (const [kind, fn] of Object.entries(handlers)) {
        es.addEventListener(kind, e => { try { fn(JSON.parse(e.data)); } catch (err) { console.error(kind, err); } });
      }
      es.onopen = () => onState && onState(true);
      es.onerror = () => {
        onState && onState(false);
        if (es.readyState === EventSource.CLOSED) { clearTimeout(retry); retry = setTimeout(open, 2000); }
      };
    };
    open();
  }

  // ---- live data that can stop: judged by when THIS browser received it (the Pi's clock may be off, it has
  // no time server on the hotspot). The last values stay until holdMs after the slowest recent gap between
  // samples, so normal jitter never blanks them; onStale() runs once samples really stop. ----
  function watchdog(onStale, holdMs = 100, maxMs = 2000) {
    const gaps = [];
    let last = 0, timer = null, alive = false;
    return {
      beat() {
        const now = performance.now();
        if (last) { gaps.push(now - last); if (gaps.length > 20) gaps.shift(); }
        last = now;
        alive = true;
        clearTimeout(timer);
        const wait = Math.min(maxMs, (gaps.length ? Math.max(...gaps) : 100) + holdMs);
        timer = setTimeout(() => { alive = false; onStale(); }, wait);
      },
      get alive() { return alive; },
    };
  }

  // ---- live sound from the Pi's microphone: raw 16-bit mono PCM over a streaming fetch (works over plain
  // http, unlike AudioWorklet), played as 20 ms Web Audio buffers. A browser plays sound only after a click
  // or key press on the page: until then `blocked` is true and resume() (in such a handler) starts it. ----
  function pcmPlayer(url, {onLevel, onState} = {}) {
    const CUSHION = 0.12, MAX_AHEAD = 0.4;  // s of queued sound: refill to / drop above (stays close to live)
    let ctx = null, gain = null, abort = null, retry = null, on = false, volume = 1;
    const state = s => onState && onState(s);
    async function run() {
      abort = new AbortController();
      state('connecting');
      try {
        const r = await fetch(`${url}?t=${Date.now()}`, {signal: abort.signal, cache: 'no-store'});
        if (!r.ok || !r.body) throw new Error(`HTTP ${r.status}`);
        const rate = Number(r.headers.get('X-Audio-Rate')) || 16000, block = Math.round(rate * 0.02);
        const reader = r.body.getReader();
        let pending = new Float32Array(block), fill = 0, odd = null, playAt = 0;
        state('live');
        for (;;) {
          const {value, done} = await reader.read();
          if (done || !on) break;
          let bytes = value;
          if (odd !== null) { const b = new Uint8Array(bytes.length + 1); b[0] = odd; b.set(bytes, 1); bytes = b; odd = null; }
          const n = bytes.length >> 1;
          if (bytes.length & 1) odd = bytes[bytes.length - 1];
          const dv = new DataView(bytes.buffer, bytes.byteOffset, n * 2);
          for (let i = 0; i < n; i++) {
            pending[fill++] = dv.getInt16(i * 2, true) / 32768;
            if (fill < block) continue;
            let peak = 0;
            for (let k = 0; k < block; k++) { const a = Math.abs(pending[k]); if (a > peak) peak = a; }
            if (onLevel) onLevel(peak);
            const now = ctx.currentTime, ahead = playAt - now;
            if (ahead < 0.01) playAt = now + CUSHION;  // ran dry, or the start: a small cushion again
            if (playAt - now <= MAX_AHEAD) {           // else far behind live (a burst): drop this piece
              const buf = ctx.createBuffer(1, block, rate);
              buf.copyToChannel(pending, 0);
              const src = ctx.createBufferSource();
              src.buffer = buf;
              src.connect(gain);
              src.start(playAt);
              playAt += block / rate;
            }
            pending = new Float32Array(block);
            fill = 0;
          }
        }
      } catch (e) {
        if (e.name !== 'AbortError') console.warn('sound:', e.message);
      }
      if (on) { state('reconnecting'); retry = setTimeout(run, 1500); }
    }
    return {
      start(rateHint) {
        if (on) return;
        on = true;
        if (ctx && rateHint && ctx.sampleRate !== rateHint) {  // the Pi's rate changed: play it unresampled
          ctx.close().catch(() => {});
          ctx = null;
        }
        if (!ctx) {
          const AC = window.AudioContext || window.webkitAudioContext;
          try { ctx = new AC({sampleRate: rateHint || 16000, latencyHint: 'interactive'}); } catch (e) { ctx = new AC(); }
          gain = ctx.createGain();
          gain.gain.value = volume;
          gain.connect(ctx.destination);
        }
        ctx.resume().catch(() => {});
        run();
      },
      stop() {
        on = false;
        clearTimeout(retry);
        if (abort) abort.abort();
        if (ctx) ctx.suspend().catch(() => {});
        state('off');
      },
      resume() { if (on && ctx) ctx.resume().catch(() => {}); },
      setVolume(v) { volume = v; if (gain) gain.gain.value = v; },
      get on() { return on; },
      get blocked() { return on && !!ctx && ctx.state !== 'running'; },
    };
  }

  // ---- match clock (counts down 3:50; the Pi keeps the time, the page interpolates) ----
  let clockBase = null;
  function setClock(c) { clockBase = {...c, at: performance.now()}; }
  function elapsed() {
    if (!clockBase) return 0;
    const e = clockBase.elapsed_s + (clockBase.running ? (performance.now() - clockBase.at) / 1000 : 0);
    return Math.min(e, clockBase.round_s);
  }
  function running() { return !!clockBase && clockBase.running && elapsed() < clockBase.round_s; }
  function phase(rules, e = elapsed()) {
    if (!rules || !clockBase) return null;
    if (e <= 0 && !clockBase.running) return {id: 'ready', label: 'Ready', hint: 'Waiting for the start', left: rules.round_s, start: 0, end: 0};
    for (const p of rules.phases) if (e < p.end) return {...p, left: p.end - e};
    return {id: 'over', label: 'Round over', hint: '', left: 0, start: rules.round_s, end: rules.round_s};
  }
  const mmss = s => { s = Math.max(0, Math.ceil(s - 1e-6)); return `${Math.floor(s / 60)}:${String(s % 60).padStart(2, '0')}`; };

  // ---- formatting ----
  const fmt = {
    num: (v, d = 0) => v == null || Number.isNaN(Number(v)) ? '–' : Number(v).toFixed(d).replace(/^-(0(\.0+)?)$/, '$1'),
    signed: v => v > 0 ? `+${v}` : `${v}`,
    uptime: ms => { const s = Math.floor(ms / 1000); return s >= 3600 ? `${Math.floor(s / 3600)} h ${Math.floor(s / 60) % 60} min` : `${Math.floor(s / 60)}:${String(s % 60).padStart(2, '0')}`; },
    time: t => new Date(t * 1000).toLocaleTimeString([], {hour: '2-digit', minute: '2-digit', second: '2-digit'}),
    bytes: n => n >= 1048576 ? `${(n / 1048576).toFixed(1)} MB` : n >= 1024 ? `${(n / 1024).toFixed(1)} KB` : `${n} B`,
  };

  // ---- symbols ----
  const STRIPE = {silver: ['#c3c8ce', '#8e959c'], gold: ['#e9bd16', '#b18a00']};
  const icons = {
    ore(kind = 'silver', cls = '') {
      const [a, b] = STRIPE[kind] || STRIPE.silver;
      return `<svg class="ico ${cls}" viewBox="0 0 32 32" aria-hidden="true">
        <path d="M5 11 16 5.5 27 11 16 16.5Z" fill="#5a5d62"/><ellipse cx="16" cy="11" rx="4.6" ry="2.3" fill="#18191b"/>
        <path d="M5 11 16 16.5V28.5L5 23Z" fill="#3a3c40"/><path d="M27 11 16 16.5V28.5L27 23Z" fill="#2a2b2e"/>
        <path d="M5 16.6 16 22.1V24.9L5 19.4Z" fill="${a}"/><path d="M27 16.6 16 22.1V24.9L27 19.4Z" fill="${b}"/></svg>`;
    },
    ball(cls = '') {
      return `<svg class="ico ${cls}" viewBox="0 0 32 32" aria-hidden="true"><circle cx="16" cy="16" r="11" fill="#f6f6f3" stroke="#8d9197" stroke-width="1.6"/>
        <g fill="#c8cbcf"><circle cx="11.5" cy="12" r="1.5"/><circle cx="16.5" cy="10" r="1.5"/><circle cx="21" cy="13.5" r="1.5"/>
        <circle cx="13" cy="17.5" r="1.5"/><circle cx="18.5" cy="18.5" r="1.5"/><circle cx="14.5" cy="22.5" r="1.5"/><circle cx="20" cy="23" r="1.2"/></g></svg>`;
    },
    upgraded(cls = '') {  // ore with a big ball sitting in its hole
      return `<svg class="ico ${cls}" viewBox="0 0 32 32" aria-hidden="true">
        <path d="M5 13 16 7.5 27 13 16 18.5Z" fill="#5a5d62"/><ellipse cx="16" cy="13" rx="4.6" ry="2.3" fill="#18191b"/>
        <path d="M5 13 16 18.5V30L5 24.5Z" fill="#3a3c40"/><path d="M27 13 16 18.5V30L27 24.5Z" fill="#2a2b2e"/>
        <path d="M5 18.4 16 23.9V26.6L5 21.1Z" fill="#c3c8ce"/><path d="M27 18.4 16 23.9V26.6L27 21.1Z" fill="#8e959c"/>
        <circle cx="16" cy="8" r="5.2" fill="#f6f6f3" stroke="#8d9197" stroke-width="1.3"/><circle cx="14.4" cy="6.8" r="1" fill="#c8cbcf"/><circle cx="17.6" cy="8.6" r="1" fill="#c8cbcf"/></svg>`;
    },
    ramp(cls = '') {  // the chevrons painted on the field before each ramp
      return `<svg class="ico ${cls}" viewBox="0 0 32 32" aria-hidden="true"><path d="M7 7l8 9-8 9M16 7l8 9-8 9" fill="none" stroke="#1c1d1f" stroke-width="4" stroke-linejoin="miter"/></svg>`;
    },
    colors(cls = '') {  // the four color boards of the upgrade zone
      return `<svg class="ico ${cls}" viewBox="0 0 32 32" aria-hidden="true"><rect x="2" y="11" width="6.5" height="10" fill="#1c7a32"/>
        <rect x="9.5" y="11" width="6.5" height="10" fill="#9b1c1c"/><rect x="17" y="11" width="6.5" height="10" fill="#9b1c1c"/>
        <rect x="24.5" y="11" width="6.5" height="10" fill="#1c7a32"/></svg>`;
    },
    angle(cls = '') {  // the angle target board ("回" pattern) turned 30 degrees
      return `<svg class="ico ${cls}" viewBox="0 0 32 32" aria-hidden="true"><g transform="rotate(-30 16 16)">
        <rect x="4" y="7" width="24" height="18" fill="#1c1d1f"/><rect x="7" y="10" width="18" height="12" fill="none" stroke="#fff" stroke-width="2"/>
        <rect x="10" y="13" width="10" height="6" fill="none" stroke="#fff" stroke-width="2"/></g></svg>`;
    },
    ar(cls = '') {  // auto robot on its line
      return `<svg class="ico ${cls}" viewBox="0 0 32 32" aria-hidden="true"><rect x="14" y="2" width="4" height="28" fill="#1c1d1f"/>
        <rect x="7" y="9" width="18" height="15" rx="2" fill="#5a5d62"/><rect x="5" y="10" width="3" height="5" fill="#1c1d1f"/>
        <rect x="24" y="10" width="3" height="5" fill="#1c1d1f"/><rect x="5" y="18" width="3" height="5" fill="#1c1d1f"/>
        <rect x="24" y="18" width="3" height="5" fill="#1c1d1f"/><circle cx="16" cy="16.5" r="4" fill="#f6f6f3" stroke="#8d9197"/></svg>`;
    },
    zone(open, cls = '') {  // the upgrade zone: four ore places, locked or open
      const c = open ? '#0ca30c' : '#8d9197';
      return `<svg class="ico ${cls}" viewBox="0 0 32 32" aria-hidden="true"><rect x="2" y="8" width="28" height="16" fill="none" stroke="${c}" stroke-width="2.5"/>
        <rect x="5" y="12" width="4.5" height="8" fill="${c}"/><rect x="11" y="12" width="4.5" height="8" fill="${c}"/>
        <rect x="16.5" y="12" width="4.5" height="8" fill="${c}"/><rect x="22.5" y="12" width="4.5" height="8" fill="${c}"/>
        ${open ? '' : '<rect x="11" y="15" width="10" height="9" rx="1" fill="#1c1d1f"/><path d="M13 15v-3a3 3 0 0 1 6 0v3" fill="none" stroke="#1c1d1f" stroke-width="2"/>'}</svg>`;
    },
  };

  return {$, $$, esc, toast, api, live, watchdog, pcmPlayer, setClock, elapsed, running, phase, mmss, fmt, icons, messages};
})();
