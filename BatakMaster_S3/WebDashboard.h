#ifndef WEB_DASHBOARD_H
#define WEB_DASHBOARD_H

#include <Arduino.h>

// ============================================================================
// PAGE 1: LIVE SCORE KIOSK PAGE  ( http://192.168.4.1/ )
// Ultra-clean white iPad-responsive player display:
//   - Lobby     : Clean START button
//   - Playing   : Timer pill, huge Score readout, subtle STOP button
//   - Game Over : Trophy, Final Score, Duration, PLAY AGAIN button
// ============================================================================
const char SCORE_PAGE_HTML[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="UTF-8">
<meta name="viewport" content="width=device-width,initial-scale=1,maximum-scale=1,user-scalable=no,viewport-fit=cover">
<meta name="apple-mobile-web-app-capable" content="yes">
<meta name="mobile-web-app-capable" content="yes">
<meta name="apple-mobile-web-app-status-bar-style" content="default">
<meta name="apple-mobile-web-app-title" content="BATAK Score">
<meta name="theme-color" content="#ffffff">
<link rel="manifest" href="/manifest.json">
<link rel="apple-touch-icon" sizes="192x192" href="/apple-touch-icon.png">
<link rel="icon" type="image/png" sizes="192x192" href="/icon-192.png">
<link rel="icon" type="image/svg+xml" href="/icon.svg">
<title>BATAK — Live Score</title>
<style>
  :root {
    --bg: #ffffff;
    --ink: #171d2d;
    --muted: #6c7589;
    --pill: #f2f4f8;
    --red: #ff2c3a;
    --red-dark: #e01d2b;
    --ring-soft: #fdeef0;
    --divider: #e6e9f0;
  }
  * {
    box-sizing: border-box;
    margin: 0;
    padding: 0;
    -webkit-tap-highlight-color: transparent;
    user-select: none;
    -webkit-user-select: none;
  }
  html, body {
    width: 100%;
    height: 100%;
    overflow: hidden;
    background: var(--bg);
    color: var(--ink);
    font-family: -apple-system, BlinkMacSystemFont, "SF Pro Display", "Segoe UI", Roboto, Helvetica, Arial, sans-serif;
    touch-action: manipulation;
  }

  /* Subtle corner target rings matching reference layout */
  .arc {
    position: fixed;
    pointer-events: none;
    z-index: 0;
    transition: opacity 0.25s ease;
  }
  .arc-tl { top: 0; left: 0; width: min(38vw, 310px); height: min(38vw, 310px); }
  .arc-br { bottom: 0; right: 0; width: min(44vw, 350px); height: min(44vw, 350px); }
  .arc-hidden { opacity: 0; }

  /* Main centered stage */
  .stage {
    position: relative;
    z-index: 2;
    width: 100%;
    height: 100dvh;
    display: flex;
    flex-direction: column;
    align-items: center;
    justify-content: center;
    padding: max(28px, env(safe-area-inset-top)) 24px max(28px, env(safe-area-inset-bottom));
  }

  .view {
    display: none;
    width: 100%;
    height: 100%;
    max-width: 680px;
    flex-direction: column;
    align-items: center;
    justify-content: center;
    text-align: center;
  }
  .view.active { display: flex; }

  /* Primary Red Pill CTA Button */
  .cta-btn {
    appearance: none;
    border: none;
    cursor: pointer;
    display: inline-flex;
    align-items: center;
    justify-content: center;
    gap: 16px;
    min-width: clamp(230px, 42vw, 340px);
    height: clamp(72px, 11vh, 96px);
    padding: 0 clamp(36px, 6vw, 56px);
    border-radius: 999px;
    background: linear-gradient(180deg, #ff3a47 0%, var(--red) 100%);
    color: #ffffff;
    font-size: clamp(1.5rem, 3.6vw, 2.25rem);
    font-weight: 800;
    letter-spacing: 0.06em;
    box-shadow: 0 14px 32px rgba(255, 44, 58, 0.34), 0 4px 10px rgba(255, 44, 58, 0.18);
    transition: transform 0.1s ease, box-shadow 0.15s ease, background 0.15s ease;
  }
  .cta-btn:active {
    transform: scale(0.96);
    background: var(--red-dark);
    box-shadow: 0 6px 16px rgba(255, 44, 58, 0.28);
  }
  .cta-btn svg {
    width: clamp(24px, 3.2vw, 34px);
    height: clamp(24px, 3.2vw, 34px);
    flex-shrink: 0;
  }

  /* View 2: Live Playing Layout */
  #viewPlay {
    justify-content: space-between;
    padding: clamp(16px, 4vh, 48px) 0 clamp(14px, 3.5vh, 40px);
  }

  .timer-pill {
    display: inline-flex;
    align-items: center;
    gap: 12px;
    background: var(--pill);
    padding: clamp(12px, 1.8vh, 18px) clamp(24px, 4vw, 38px);
    border-radius: 999px;
    font-size: clamp(1.7rem, 4.2vw, 2.75rem);
    font-weight: 800;
    color: var(--ink);
    font-variant-numeric: tabular-nums;
    letter-spacing: -0.01em;
  }
  .timer-pill svg {
    width: clamp(24px, 3.4vw, 36px);
    height: clamp(24px, 3.4vw, 36px);
    color: #2b3449;
  }
  .timer-pill.low {
    background: #fff0f1;
    color: var(--red);
  }
  .timer-pill.low svg { color: var(--red); }

  .score-center {
    display: flex;
    flex-direction: column;
    align-items: center;
    justify-content: center;
  }
  .score-num {
    font-size: clamp(8.5rem, 30vh, 18rem);
    font-weight: 900;
    line-height: 0.94;
    letter-spacing: -0.04em;
    color: var(--ink);
    font-variant-numeric: tabular-nums;
    transition: transform 0.12s cubic-bezier(0.2, 0.9, 0.3, 1.2);
  }
  .score-num.pop { transform: scale(1.09); }
  .score-num.countdown { color: var(--red); }

  .score-lbl {
    margin-top: clamp(8px, 2vh, 22px);
    font-size: clamp(1.2rem, 2.8vw, 1.9rem);
    font-weight: 700;
    letter-spacing: 0.24em;
    text-transform: uppercase;
    color: var(--muted);
  }

  .stop-btn {
    appearance: none;
    cursor: pointer;
    display: inline-flex;
    align-items: center;
    justify-content: center;
    gap: 10px;
    height: clamp(50px, 7vh, 62px);
    padding: 0 clamp(26px, 4.5vw, 40px);
    border-radius: 999px;
    background: #ffffff;
    border: 2px solid #e2e6ef;
    color: var(--muted);
    font-size: clamp(0.95rem, 2vw, 1.15rem);
    font-weight: 700;
    letter-spacing: 0.08em;
    text-transform: uppercase;
    transition: border-color 0.15s, color 0.15s, transform 0.08s;
  }
  .stop-btn:active {
    transform: scale(0.96);
    border-color: var(--red);
    color: var(--red);
  }

  /* View 3: Final Score Layout */
  #viewOver {
    gap: clamp(14px, 2.8vh, 28px);
  }
  .trophy-wrap {
    width: clamp(120px, 22vh, 195px);
    height: clamp(110px, 20vh, 175px);
    display: flex;
    align-items: center;
    justify-content: center;
  }
  .trophy-wrap svg { width: 100%; height: 100%; }

  .final-lbl {
    font-size: clamp(1.35rem, 3.2vw, 2.05rem);
    font-weight: 700;
    color: var(--muted);
  }
  .final-num {
    font-size: clamp(5.2rem, 16vh, 9.5rem);
    font-weight: 900;
    line-height: 0.95;
    letter-spacing: -0.04em;
    color: var(--ink);
    font-variant-numeric: tabular-nums;
  }
  .divider {
    width: clamp(160px, 34vw, 280px);
    height: 2px;
    background: var(--divider);
    border-radius: 2px;
  }
  .final-time {
    display: inline-flex;
    align-items: center;
    gap: 10px;
    font-size: clamp(1.35rem, 3vw, 2rem);
    font-weight: 800;
    color: var(--ink);
    font-variant-numeric: tabular-nums;
  }
  .final-time svg {
    width: clamp(22px, 2.8vw, 30px);
    height: clamp(22px, 2.8vw, 30px);
    color: var(--muted);
  }

  /* Landscape iPad fine-tuning */
  @media (orientation: landscape) and (max-height: 620px) {
    .score-num { font-size: clamp(6.5rem, 36vh, 12rem); }
    .trophy-wrap { width: 110px; height: 100px; }
    .final-num { font-size: 4.5rem; }
  }
</style>
</head>
<body>

<!-- Subtle target rings (top-left shown on Start; bottom-right shown on Start & Play) -->
<svg id="arcTL" class="arc arc-tl" viewBox="0 0 260 260" fill="none">
  <circle cx="0" cy="0" r="215" stroke="#f7f8fb" stroke-width="58"/>
  <circle cx="0" cy="0" r="130" stroke="#fdecee" stroke-width="40"/>
  <circle cx="0" cy="0" r="108" stroke="#ff3b47" stroke-width="18"/>
</svg>
<svg id="arcBR" class="arc arc-br" viewBox="0 0 280 280" fill="none">
  <circle cx="280" cy="280" r="225" stroke="#f7f8fb" stroke-width="58"/>
  <circle cx="280" cy="280" r="145" stroke="#fdecee" stroke-width="46"/>
  <circle cx="280" cy="280" r="118" stroke="#ff3b47" stroke-width="18"/>
</svg>

<main class="stage">
  <!-- SCREEN 1: START / READY -->
  <section id="viewStart" class="view active">
    <button class="cta-btn" onclick="startGame()">
      <svg viewBox="0 0 24 24" fill="currentColor"><path d="M6 4.5v15a1 1 0 0 0 1.52.85l12.2-7.5a1 1 0 0 0 0-1.7L7.52 3.65A1 1 0 0 0 6 4.5z"/></svg>
      <span>START</span>
    </button>
  </section>

  <!-- SCREEN 2: LIVE GAMEPLAY / COUNTDOWN -->
  <section id="viewPlay" class="view">
    <div id="timerPill" class="timer-pill">
      <svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2.4" stroke-linecap="round" stroke-linejoin="round">
        <circle cx="12" cy="12" r="9.5"/>
        <polyline points="12 6.5 12 12 16 14"/>
      </svg>
      <span id="timerText">60s</span>
    </div>

    <div class="score-center">
      <div id="liveScore" class="score-num">0</div>
      <div id="liveLabel" class="score-lbl">SCORE</div>
    </div>

    <button class="stop-btn" onclick="stopGame()">
      <svg width="16" height="16" viewBox="0 0 24 24" fill="currentColor"><rect x="4" y="4" width="16" height="16" rx="3"/></svg>
      <span>STOP</span>
    </button>
  </section>

  <!-- SCREEN 3: FINAL SCORE / PLAY AGAIN -->
  <section id="viewOver" class="view">
    <div class="trophy-wrap">
      <svg viewBox="0 0 220 185" fill="none">
        <defs>
          <radialGradient id="tglow" cx="50%" cy="55%" r="50%">
            <stop offset="0%" stop-color="#ffe799" stop-opacity="0.55"/>
            <stop offset="100%" stop-color="#ffe799" stop-opacity="0"/>
          </radialGradient>
          <linearGradient id="goldMain" x1="0" y1="0" x2="1" y2="1">
            <stop offset="0%" stop-color="#ffd54f"/>
            <stop offset="55%" stop-color="#ffbe26"/>
            <stop offset="100%" stop-color="#f39c12"/>
          </linearGradient>
        </defs>
        <ellipse cx="110" cy="96" rx="92" ry="74" fill="url(#tglow)"/>
        <!-- Celebration rays -->
        <line x1="34" y1="54" x2="54" y2="66" stroke="#ffbe26" stroke-width="7" stroke-linecap="round"/>
        <line x1="28" y1="90" x2="50" y2="96" stroke="#ffd24d" stroke-width="7" stroke-linecap="round"/>
        <line x1="186" y1="54" x2="166" y2="66" stroke="#ffbe26" stroke-width="7" stroke-linecap="round"/>
        <line x1="192" y1="90" x2="170" y2="96" stroke="#ffd24d" stroke-width="7" stroke-linecap="round"/>
        <!-- Handles -->
        <path d="M72 44 H55 C47 44 45 55 48 68 C52 82 64 90 77 92" stroke="#f5a623" stroke-width="9" stroke-linecap="round" fill="none"/>
        <path d="M148 44 H165 C173 44 175 55 172 68 C168 82 156 90 143 92" stroke="#f5a623" stroke-width="9" stroke-linecap="round" fill="none"/>
        <!-- Cup body -->
        <path d="M70 32 H150 V74 C150 98 133 116 110 116 C87 116 70 98 70 74 Z" fill="url(#goldMain)"/>
        <!-- Top rim & highlight -->
        <rect x="64" y="24" width="92" height="12" rx="6" fill="#ffca28"/>
        <path d="M84 44 V74 C84 87 91 97 101 102" stroke="#fff2b2" stroke-width="6" stroke-linecap="round" opacity="0.65"/>
        <!-- Stem & base -->
        <rect x="101" y="114" width="18" height="26" rx="4" fill="#f39c12"/>
        <path d="M82 140 H138 L144 156 H76 Z" fill="#ffbe26"/>
        <rect x="70" y="154" width="80" height="12" rx="6" fill="#f39c12"/>
      </svg>
    </div>

    <div class="final-lbl">Final Score</div>
    <div id="finalScore" class="final-num">0</div>
    <div class="divider"></div>
    <div class="final-time">
      <svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2.3" stroke-linecap="round" stroke-linejoin="round">
        <circle cx="12" cy="12" r="9.5"/>
        <polyline points="12 6.5 12 12 16 14"/>
      </svg>
      <span id="finalDur">60s</span>
    </div>

    <button class="cta-btn" style="margin-top:6px;" onclick="startGame()">
      <svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2.8" stroke-linecap="round" stroke-linejoin="round">
        <path d="M21 12a9 9 0 1 1-2.64-6.36"/>
        <polyline points="21 3 21 9 15 9"/>
      </svg>
      <span>PLAY AGAIN</span>
    </button>
  </section>
</main>

<script>
let lastScore = -1;
let audioCtx = null;
let prevState = 0, prevCd = 99;

function unlockAudio() {
  try {
    if (!audioCtx && (window.AudioContext || window.webkitAudioContext)) {
      audioCtx = new (window.AudioContext || window.webkitAudioContext)();
    }
    if (audioCtx && audioCtx.state === 'suspended') audioCtx.resume();
  } catch (e) {}
}

function tone(freq, ms, type='sine', vol=0.12) {
  if (!audioCtx) return;
  try {
    const o = audioCtx.createOscillator();
    const g = audioCtx.createGain();
    o.type = type; o.frequency.value = freq;
    g.gain.setValueAtTime(vol, audioCtx.currentTime);
    g.gain.exponentialRampToValueAtTime(0.001, audioCtx.currentTime + ms / 1000);
    o.connect(g); g.connect(audioCtx.destination);
    o.start(); o.stop(audioCtx.currentTime + ms / 1000);
  } catch (e) {}
}

async function startGame() {
  unlockAudio();
  try {
    const r = await fetch('/api/cmd?action=start', { method: 'POST' });
    if (r.ok) render(await r.json());
  } catch (e) {}
}

async function stopGame() {
  unlockAudio();
  try {
    const r = await fetch('/api/cmd?action=stop', { method: 'POST' });
    if (r.ok) render(await r.json());
  } catch (e) {}
}

function render(s) {
  if (!s) return;

  // Toggle corner arcs to match each clean screen state
  const arcTL = document.getElementById('arcTL');
  const arcBR = document.getElementById('arcBR');
  arcTL.classList.toggle('arc-hidden', s.state !== 0);
  arcBR.classList.toggle('arc-hidden', s.state === 3);

  document.getElementById('viewStart').classList.toggle('active', s.state === 0);
  document.getElementById('viewPlay').classList.toggle('active', s.state === 1 || s.state === 2);
  document.getElementById('viewOver').classList.toggle('active', s.state === 3);

  // Subtle sound cues once unlocked by user tap
  if (s.state === 1 && s.cd !== prevCd) tone(s.cd === 0 ? 960 : 520, 110, 'triangle');
  if (s.state === 2 && lastScore >= 0 && s.score > lastScore) tone(880, 95, 'sine', 0.14);
  if (s.state === 3 && prevState === 2) { tone(660, 140); setTimeout(() => tone(880, 260), 150); }
  prevState = s.state;
  prevCd = s.cd;

  // Live Play / Countdown screen
  const scoreEl = document.getElementById('liveScore');
  const lblEl   = document.getElementById('liveLabel');
  const pillEl  = document.getElementById('timerPill');
  const timeEl  = document.getElementById('timerText');

  if (s.state === 1) {
    timeEl.textContent = (s.cfgSec || 60) + 's';
    pillEl.classList.remove('low');
    scoreEl.textContent = s.cd > 0 ? s.cd : 'GO';
    scoreEl.classList.add('countdown');
    lblEl.textContent = 'GET READY';
  } else if (s.state === 2) {
    const secLeft = Math.ceil((s.remMs || 0) / 1000);
    timeEl.textContent = secLeft + 's';
    pillEl.classList.toggle('low', secLeft <= 10);
    scoreEl.classList.remove('countdown');
    scoreEl.textContent = s.score;
    lblEl.textContent = 'SCORE';
    if (lastScore >= 0 && s.score !== lastScore) {
      scoreEl.classList.remove('pop');
      void scoreEl.offsetWidth;
      scoreEl.classList.add('pop');
      setTimeout(() => scoreEl.classList.remove('pop'), 130);
    }
  }

  // Final Score screen
  document.getElementById('finalScore').textContent = s.score;
  document.getElementById('finalDur').textContent   = (s.cfgSec || 60) + 's';

  lastScore = s.score;
}

function connectStream() {
  const es = new EventSource('/events');
  es.onmessage = (e) => { try { render(JSON.parse(e.data)); } catch (err) {} };
}

setInterval(async () => {
  try {
    const r = await fetch('/api/state');
    if (r.ok) render(await r.json());
  } catch (e) {}
}, 1500);

connectStream();
fetch('/api/state').then(r => r.json()).then(render).catch(() => {});
if ('serviceWorker' in navigator && window.isSecureContext) {
  navigator.serviceWorker.register('/sw.js').catch(() => {});
}
</script>
</body>
</html>
)rawliteral";

// ============================================================================
// PAGE 2: ADMIN & SETUP PAGE  ( http://192.168.4.1/admin )
// Clean, iPad-responsive operator console for Settings, 10-Pod Pairing & Stats
// ============================================================================
const char ADMIN_PAGE_HTML[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="UTF-8">
<meta name="viewport" content="width=device-width,initial-scale=1,maximum-scale=1">
<meta name="apple-mobile-web-app-capable" content="yes">
<meta name="mobile-web-app-capable" content="yes">
<meta name="apple-mobile-web-app-status-bar-style" content="default">
<meta name="apple-mobile-web-app-title" content="BATAK Admin">
<meta name="theme-color" content="#f6f7fb">
<link rel="manifest" href="/admin-manifest.json">
<link rel="apple-touch-icon" sizes="192x192" href="/apple-touch-icon.png">
<link rel="icon" type="image/png" sizes="192x192" href="/icon-192.png">
<link rel="icon" type="image/svg+xml" href="/icon.svg">
<title>BATAK — Admin Panel</title>
<style>
  :root {
    --bg: #f6f7fb;
    --card: #ffffff;
    --soft: #f1f3f8;
    --border: #e3e7f0;
    --ink: #171d2d;
    --muted: #67728a;
    --red: #ff2c3a;
    --green: #12b76a;
    --amber: #f59e0b;
    --blue: #2563eb;
  }
  * { box-sizing: border-box; margin: 0; padding: 0; font-family: -apple-system, BlinkMacSystemFont, "Segoe UI", Roboto, sans-serif; }
  body { background: var(--bg); color: var(--ink); padding: 16px; max-width: 1120px; margin: 0 auto; }

  header {
    display: flex; flex-wrap: wrap; align-items: center; justify-content: space-between;
    gap: 10px; margin-bottom: 16px; padding-bottom: 14px; border-bottom: 1px solid var(--border);
  }
  .h-left { display: flex; align-items: center; gap: 10px; flex-wrap: wrap; }
  .h-left h1 { font-size: 1.25rem; font-weight: 800; letter-spacing: -0.01em; }
  .pill {
    font-size: 0.78rem; font-weight: 700; padding: 6px 12px; border-radius: 999px;
    background: var(--card); border: 1px solid var(--border); color: var(--muted);
  }
  .pill.ok { color: #057a44; background: #ecfdf3; border-color: #abefc6; }
  .pill.warn { color: #b45309; background: #fffbeb; border-color: #fde68a; }

  .btn {
    cursor: pointer; border: 1px solid var(--border); border-radius: 10px;
    padding: 9px 14px; font-weight: 700; font-size: 0.86rem;
    background: var(--card); color: var(--ink); text-decoration: none;
    display: inline-flex; align-items: center; justify-content: center; gap: 6px;
    transition: transform 0.06s, background 0.12s;
  }
  .btn:active { transform: scale(0.97); }
  .btn-red { background: var(--red); border-color: var(--red); color: #fff; }
  .btn-dark { background: var(--ink); border-color: var(--ink); color: #fff; }
  .btn-sm { padding: 6px 11px; font-size: 0.78rem; border-radius: 8px; }

  .grid-2 { display: grid; grid-template-columns: 1.1fr 1fr; gap: 16px; margin-bottom: 16px; }
  @media (max-width: 820px) { .grid-2 { grid-template-columns: 1fr; } }

  .card {
    background: var(--card); border: 1px solid var(--border);
    border-radius: 16px; padding: 18px;
    box-shadow: 0 2px 10px rgba(23, 29, 45, 0.03);
  }
  .card-head {
    display: flex; justify-content: space-between; align-items: center;
    margin-bottom: 14px;
  }
  .card-head h2 { font-size: 0.9rem; text-transform: uppercase; letter-spacing: 0.07em; color: var(--muted); }

  .live-strip {
    display: grid; grid-template-columns: repeat(3, 1fr); gap: 10px; margin-bottom: 12px;
  }
  .kpi {
    background: var(--soft); border-radius: 12px; padding: 12px; text-align: center;
  }
  .kpi .k { font-size: 0.72rem; font-weight: 700; color: var(--muted); text-transform: uppercase; }
  .kpi .v { font-size: 1.75rem; font-weight: 900; margin-top: 2px; font-variant-numeric: tabular-nums; }

  .mini-stats {
    display: grid; grid-template-columns: repeat(4, 1fr); gap: 8px; margin-bottom: 14px;
  }
  @media (max-width: 520px) { .mini-stats { grid-template-columns: repeat(2, 1fr); } }
  .ms { background: #fafbfe; border: 1px solid var(--border); border-radius: 10px; padding: 8px; text-align: center; }
  .ms .k { font-size: 0.7rem; color: var(--muted); font-weight: 600; }
  .ms .v { font-size: 1rem; font-weight: 800; margin-top: 2px; font-variant-numeric: tabular-nums; }

  .ctrl-row { display: flex; gap: 10px; }
  .ctrl-row .btn { flex: 1; padding: 12px; font-size: 0.95rem; }

  .presets { display: grid; grid-template-columns: repeat(4, 1fr); gap: 6px; margin-top: 10px; }
  @media (max-width: 520px) { .presets { grid-template-columns: repeat(2, 1fr); } }

  .field { display: flex; align-items: center; justify-content: space-between; gap: 10px; margin-bottom: 11px; font-size: 0.88rem; font-weight: 600; }
  .field input[type="number"] {
    width: 96px; padding: 7px 10px; border-radius: 8px; border: 1px solid var(--border);
    background: var(--soft); color: var(--ink); font-weight: 700; text-align: right;
  }
  .field input[type="range"] { flex: 1; accent-color: var(--red); }

  .swatches { display: flex; gap: 8px; align-items: center; flex-wrap: wrap; }
  .swatch { width: 26px; height: 26px; border-radius: 50%; cursor: pointer; border: 2px solid var(--border); }
  input[type="color"] { width: 34px; height: 30px; border: none; background: none; cursor: pointer; }
  .chk { display: flex; align-items: center; gap: 8px; margin: 8px 0; font-size: 0.84rem; color: var(--muted); cursor: pointer; }

  .pair-banner {
    display: none; background: #fffbeb; border: 1px solid #f59e0b; color: #92400e;
    padding: 12px 16px; border-radius: 12px; margin-bottom: 14px;
    align-items: center; justify-content: space-between; gap: 10px; font-weight: 700;
  }
  .pair-banner.show { display: flex; }

  .pods-grid { display: grid; grid-template-columns: repeat(5, 1fr); gap: 10px; }
  @media (max-width: 860px) { .pods-grid { grid-template-columns: repeat(2, 1fr); } }
  .pod {
    background: #fafbfe; border: 2px solid var(--border); border-radius: 12px; padding: 12px;
    transition: border-color 0.12s, background 0.12s;
  }
  .pod.online { border-color: #bfdbfe; background: #ffffff; }
  .pod.active-target { border-color: var(--amber); background: #fffbeb; }
  .pod.just-hit { border-color: var(--green); background: #ecfdf3; }
  .pod.just-wrong { border-color: var(--red); background: #fff1f2; }
  .pod-top { display: flex; justify-content: space-between; align-items: center; margin-bottom: 6px; font-weight: 800; }
  .dot { width: 10px; height: 10px; border-radius: 50%; background: #cbd5e1; }
  .dot.on { background: var(--green); }
  .pod-meta { font-size: 0.72rem; color: var(--muted); font-family: ui-monospace, monospace; margin-bottom: 9px; line-height: 1.45; }
  .pod-acts { display: flex; gap: 6px; }
  .pod-acts .btn { flex: 1; }

  .unassigned { margin-top: 14px; display: none; }
  .unassigned.show { display: block; }
  .u-row {
    display: flex; flex-wrap: wrap; align-items: center; justify-content: space-between; gap: 8px;
    padding: 10px 12px; margin-top: 8px; border-radius: 10px;
    background: #f5f3ff; border: 1px solid #ddd6fe; font-size: 0.85rem;
  }
  select { background: #fff; color: var(--ink); border: 1px solid var(--border); border-radius: 7px; padding: 5px 8px; font-weight: 600; }
</style>
</head>
<body>

<header>
  <div class="h-left">
    <h1>BATAK Admin Console</h1>
    <span id="connPill" class="pill warn">Connecting...</span>
    <span id="podsPill" class="pill">0 / 10 Online</span>
  </div>
  <div style="display:flex; gap:8px; align-items:center; flex-wrap:wrap;">
    <span class="pill">High Score: <strong id="hiScore">0</strong></span>
    <button class="btn btn-sm" onclick="apiCmd('reset_hi')">Reset High</button>
    <a class="btn btn-red btn-sm" href="/">Open Live Score Page →</a>
  </div>
</header>

<div id="pairBanner" class="pair-banner">
  <span id="pairText">Pairing Armed: Press physical button on Pod #1 now...</span>
  <button class="btn btn-sm" onclick="apiCmd('cancel_pair')">Cancel</button>
</div>

<div class="grid-2">
  <!-- MATCH CONTROL & TELEMETRY -->
  <div class="card">
    <div class="card-head">
      <h2>Match Control & Stats</h2>
      <span id="stateBadge" class="pill">LOBBY</span>
    </div>

    <div class="live-strip">
      <div class="kpi"><div class="k">Score</div><div id="vScore" class="v" style="color:var(--green)">0</div></div>
      <div class="kpi"><div class="k">Timer</div><div id="vTime" class="v">60s</div></div>
      <div class="kpi"><div class="k">Active Pod</div><div id="vActive" class="v" style="color:var(--amber)">—</div></div>
    </div>

    <div class="mini-stats">
      <div class="ms"><div class="k">Hits</div><div id="stHits" class="v">0</div></div>
      <div class="ms"><div class="k">Wrong Btn</div><div id="stWrong" class="v" style="color:var(--red)">0</div></div>
      <div class="ms"><div class="k">Timeouts</div><div id="stMiss" class="v">0</div></div>
      <div class="ms"><div class="k">Accuracy</div><div id="stAcc" class="v">100%</div></div>
      <div class="ms"><div class="k">Last React</div><div id="stLastRt" class="v">—</div></div>
      <div class="ms"><div class="k">Avg React</div><div id="stAvgRt" class="v">—</div></div>
      <div class="ms"><div class="k">Best React</div><div id="stBestRt" class="v">—</div></div>
      <div class="ms"><div class="k">Streak</div><div id="stStreak" class="v">0</div></div>
    </div>

    <div class="ctrl-row">
      <button class="btn btn-red" onclick="saveSettings().then(() => apiCmd('start'))">▶ Start Game</button>
      <button class="btn" onclick="apiCmd('stop')">■ Stop / Reset</button>
    </div>

    <div class="presets">
      <button class="btn btn-sm" onclick="applyPreset(60, 2000)">Easy 2.0s</button>
      <button class="btn btn-sm" onclick="applyPreset(60, 1400)">Normal 1.4s</button>
      <button class="btn btn-sm" onclick="applyPreset(45, 950)">Fast 0.95s</button>
      <button class="btn btn-sm" onclick="applyPreset(30, 650)">Pro 0.65s</button>
    </div>
  </div>

  <!-- GAME & LED SETTINGS -->
  <div class="card">
    <div class="card-head">
      <h2>Game & Strip Settings</h2>
      <button class="btn btn-dark btn-sm" onclick="saveSettings()">Save & Sync</button>
    </div>

    <div class="field">
      <label>Game Duration (seconds)</label>
      <input id="inGameSec" type="number" min="10" max="600" step="5" value="60" onchange="markDirty()">
    </div>

    <div class="field">
      <label>Strip Travel / Timeout (ms)</label>
      <input id="inTimeoutMs" type="number" min="250" max="5000" step="50" value="1500" onchange="markDirty()">
    </div>
    <div class="field">
      <input id="inTimeoutRange" type="range" min="350" max="3500" step="50" value="1500"
             oninput="document.getElementById('inTimeoutMs').value=this.value; markDirty();">
    </div>

    <div class="field" style="margin-top:8px;">
      <label>Active Target Color</label>
      <div class="swatches">
        <div class="swatch" style="background:#ffb400" title="Amber" onclick="pickHex('#ffb400')"></div>
        <div class="swatch" style="background:#ffffff" title="White" onclick="pickHex('#ffffff')"></div>
        <div class="swatch" style="background:#00d4ff" title="Cyan" onclick="pickHex('#00d4ff')"></div>
        <div class="swatch" style="background:#ff5500" title="Orange" onclick="pickHex('#ff5500')"></div>
        <div class="swatch" style="background:#e11d48" title="Rose" onclick="pickHex('#e11d48')"></div>
        <input id="inColor" type="color" value="#ffb400" onchange="markDirty(); saveSettings();">
      </div>
    </div>

    <div class="field">
      <label>LED Brightness (<span id="brtPct">80%</span>)</label>
      <input id="inBrt" type="range" min="30" max="255" value="205"
             oninput="document.getElementById('brtPct').textContent=Math.round(this.value*100/255)+'%'; markDirty();"
             onchange="saveSettings()">
    </div>

    <label class="chk">
      <input id="chkKeepBlue" type="checkbox" onchange="markDirty(); saveSettings();">
      <span>Keep active button <b>Blue</b> (strip-only visual cue)</span>
    </label>

    <label class="chk">
      <input id="chkRevStrip" type="checkbox" onchange="markDirty(); saveSettings();">
      <span>Reverse strip direction (LED 0 → 119 instead of 119 → 0)</span>
    </label>

    <div style="margin-top:12px;">
      <button class="btn btn-sm" style="width:100%;" onclick="apiCmd('test_all')">Test Sweep All Online Pods</button>
    </div>
  </div>
</div>

<!-- 10-POD PAIRING & DIAGNOSTIC GRID -->
<div class="card">
  <div class="card-head">
    <h2>10 Wireless Target Pods (ESP-NOW Ch 1)</h2>
    <span style="font-size:0.78rem; color:var(--muted);">Click <b>Pair</b> then press that physical pod's button</span>
  </div>
  <div id="podsGrid" class="pods-grid"></div>

  <div id="unassignedBox" class="unassigned">
    <div class="card-head" style="margin-top:12px; margin-bottom:4px;">
      <h2 style="color:#6d28d9;">Unassigned Pods Detected Nearby (ID = 0)</h2>
    </div>
    <div id="unassignedList"></div>
  </div>
</div>

<script>
let formDirty = false;

const podsGrid = document.getElementById('podsGrid');
for (let i = 1; i <= 10; i++) {
  const el = document.createElement('div');
  el.className = 'pod';
  el.id = 'podCard' + i;
  el.innerHTML = `
    <div class="pod-top">
      <span>POD #${i}</span>
      <span id="podDot${i}" class="dot"></span>
    </div>
    <div id="podMeta${i}" class="pod-meta">Not paired<br>Offline</div>
    <div class="pod-acts">
      <button class="btn btn-sm" onclick="apiCmd('test_pod&id=${i}')">Test</button>
      <button class="btn btn-sm btn-dark" onclick="apiCmd('arm_pair&id=${i}')">Pair</button>
    </div>`;
  podsGrid.appendChild(el);
}

function markDirty() { formDirty = true; }
function pickHex(hex) { document.getElementById('inColor').value = hex; formDirty = true; saveSettings(); }
function rgbToHex(r, g, b) { return '#' + [r, g, b].map(x => x.toString(16).padStart(2, '0')).join(''); }

async function apiCmd(qs) {
  try {
    const r = await fetch('/api/cmd?action=' + qs, { method: 'POST' });
    if (r.ok) renderAdmin(await r.json());
  } catch (e) {}
}

async function applyPreset(sec, ms) {
  document.getElementById('inGameSec').value = sec;
  document.getElementById('inTimeoutMs').value = ms;
  document.getElementById('inTimeoutRange').value = ms;
  await saveSettings();
}

async function saveSettings() {
  const sec = parseInt(document.getElementById('inGameSec').value) || 60;
  const ms  = parseInt(document.getElementById('inTimeoutMs').value) || 1500;
  document.getElementById('inTimeoutRange').value = ms;
  const hex = document.getElementById('inColor').value.replace('#', '');
  const r = parseInt(hex.substring(0,2), 16) || 255;
  const g = parseInt(hex.substring(2,4), 16) || 180;
  const b = parseInt(hex.substring(4,6), 16) || 0;
  const brt = parseInt(document.getElementById('inBrt').value) || 205;
  const keepBlue = document.getElementById('chkKeepBlue').checked ? 1 : 0;
  const revStrip = document.getElementById('chkRevStrip').checked ? 1 : 0;
  formDirty = false;
  await apiCmd(`settings&sec=${sec}&ms=${ms}&r=${r}&g=${g}&b=${b}&brt=${brt}&keepBlue=${keepBlue}&rev=${revStrip}`);
}

function assignUnpaired(mac) {
  const sel = document.getElementById('sel_' + mac);
  if (sel) apiCmd(`assign_mac&mac=${encodeURIComponent(mac)}&id=${sel.value}`);
}

function renderAdmin(s) {
  if (!s) return;
  const labels = ['LOBBY', 'COUNTDOWN', 'PLAYING', 'FINISHED'];
  document.getElementById('stateBadge').textContent = labels[s.state] || 'LOBBY';
  document.getElementById('vScore').textContent = s.score;
  document.getElementById('hiScore').textContent = s.hi;
  document.getElementById('vTime').textContent = (s.state === 1) ? ('CD ' + s.cd) : (Math.ceil((s.remMs || 0) / 1000) + 's');
  document.getElementById('vActive').textContent = (s.state === 2 && s.activePod > 0) ? ('#' + s.activePod) : '—';

  document.getElementById('stHits').textContent = s.hits;
  document.getElementById('stWrong').textContent = s.wrong;
  document.getElementById('stMiss').textContent = s.miss;
  const tot = s.hits + s.wrong + s.miss;
  document.getElementById('stAcc').textContent = (tot > 0 ? Math.round((s.hits * 100) / tot) : 100) + '%';
  document.getElementById('stLastRt').textContent = s.lastRt > 0 ? (s.lastRt + ' ms') : '—';
  document.getElementById('stAvgRt').textContent  = s.avgRt > 0  ? (s.avgRt + ' ms')  : '—';
  document.getElementById('stBestRt').textContent = s.bestRt > 0 ? (s.bestRt + ' ms') : '—';
  document.getElementById('stStreak').textContent = s.streak;

  const pb = document.getElementById('pairBanner');
  if (s.pairPod > 0) {
    pb.classList.add('show');
    document.getElementById('pairText').textContent =
      `Pairing Armed for POD #${s.pairPod} — tap the physical button on Pod #${s.pairPod} now!`;
  } else {
    pb.classList.remove('show');
  }

  if (!formDirty && s.cfgMs) {
    document.getElementById('inGameSec').value = s.cfgSec;
    document.getElementById('inTimeoutMs').value = s.cfgMs;
    document.getElementById('inTimeoutRange').value = s.cfgMs;
    document.getElementById('inColor').value = rgbToHex(s.cfgR, s.cfgG, s.cfgB);
    document.getElementById('inBrt').value = s.cfgBrt;
    document.getElementById('brtPct').textContent = Math.round(s.cfgBrt * 100 / 255) + '%';
    document.getElementById('chkKeepBlue').checked = !!(s.cfgFlags & 2);
    document.getElementById('chkRevStrip').checked = !!(s.cfgFlags & 1);
  }

  let onCnt = 0;
  if (Array.isArray(s.pods)) {
    s.pods.forEach((p, idx) => {
      const id = idx + 1;
      if (p.on) onCnt++;
      const card = document.getElementById('podCard' + id);
      const dot  = document.getElementById('podDot' + id);
      const meta = document.getElementById('podMeta' + id);
      dot.className = 'dot' + (p.on ? ' on' : '');
      let cls = 'pod' + (p.on ? ' online' : '');
      let st = p.on ? 'Online (Idle)' : (p.paired ? 'Offline' : 'Not Paired');
      if (s.activePod === id && s.state === 2) { cls += ' active-target'; st = 'ACTIVE TARGET'; }
      else if (p.ev === 1) { cls += ' just-hit'; st = `HIT (${p.rt}ms)`; }
      else if (p.ev === 2) { cls += ' just-wrong'; st = 'WRONG / MISS'; }
      card.className = cls;
      meta.innerHTML = `${p.paired ? p.mac : 'Unpaired'}<br>${st}`;
    });
  }
  document.getElementById('podsPill').textContent = `${onCnt} / 10 Online`;

  const uBox = document.getElementById('unassignedBox');
  const uList = document.getElementById('unassignedList');
  if (Array.isArray(s.unassigned) && s.unassigned.length > 0) {
    uBox.classList.add('show');
    uList.innerHTML = s.unassigned.map(mac => {
      let opts = '';
      for (let k = 1; k <= 10; k++) opts += `<option value="${k}">Pod #${k}</option>`;
      return `<div class="u-row">
        <span>Unassigned Pod: <b>${mac}</b></span>
        <div style="display:flex;gap:6px;align-items:center;">
          <button class="btn btn-sm" onclick="apiCmd('blink_mac&mac=${encodeURIComponent(mac)}')">Blink</button>
          <select id="sel_${mac}">${opts}</select>
          <button class="btn btn-sm btn-dark" onclick="assignUnpaired('${mac}')">Assign</button>
        </div>
      </div>`;
    }).join('');
  } else {
    uBox.classList.remove('show');
  }
}

function connectStream() {
  const pill = document.getElementById('connPill');
  const es = new EventSource('/events');
  es.onopen = () => { pill.textContent = 'Live Connected'; pill.className = 'pill ok'; };
  es.onmessage = (e) => { try { renderAdmin(JSON.parse(e.data)); } catch (err) {} };
  es.onerror = () => { pill.textContent = 'Reconnecting...'; pill.className = 'pill warn'; };
}

setInterval(async () => {
  try {
    const r = await fetch('/api/state');
    if (r.ok) renderAdmin(await r.json());
  } catch (e) {}
}, 1500);

connectStream();
fetch('/api/state').then(r => r.json()).then(renderAdmin).catch(() => {});
</script>
</body>
</html>
)rawliteral";

#endif // WEB_DASHBOARD_H
