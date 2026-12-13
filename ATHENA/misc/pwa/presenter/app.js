'use strict';

const el = id => document.getElementById(id);
const buttons = ['first','previous','next','last','black','laser','timerPause','timerReset','start','stop'];
let connected = false;
let approved = false;
let lastRevision = '';
let state = {active:false,page:0,count:0,finished:false,black:false,timerPaused:false,elapsedSeconds:0};
let laserEnabled = false;
let motion = null;
let pendingPointer, pointerBusy = false, lastPointerSent = 0;
function clearPicture(which) {
  const image = el(which+'Image');
  image.removeAttribute('src');
  image.classList.remove('visible');
  el(which+'Placeholder').classList.remove('hidden');
}

function statusText(message, kind = '') {
  const item = el('connection');
  // The controller's normal state requires no explanatory badge. Show a
  // status only when connecting, awaiting approval or encountering a problem.
  const display = message && message !== 'Connected';
  item.textContent = display ? message : '';
  item.hidden = !display;
  item.className = `connection ${kind}`;
}
function note(message) { el('notice').textContent = message; }

async function send(command, fields = {}) {
  if (!approved) return;
  try {
    const response = await fetch('/api/action', {
      method:'POST', credentials:'same-origin', cache:'no-store', keepalive:command==='pointer-hide',
      headers:{'Content-Type':'application/json','X-Athena-Presenter':'1'},
      body:JSON.stringify({command,...fields})
    });
    if (response.status === 401 || response.status === 403) {
      approved = false;
      connected = false;
      note('Presenter permission is no longer valid.');
    } else if (!response.ok && response.status !== 429) {
      note('ATHENA rejected the command.');
    } else note('');
    return response.status;
  } catch (_) { statusText('Disconnected','error'); }
}

async function connect() {
  try {
    const response = await fetch('/api/connect', {
      method:'POST', credentials:'same-origin', cache:'no-store',
      headers:{'Content-Type':'application/json','X-Athena-Presenter':'1'},
      body:JSON.stringify({device:navigator.userAgentData?.platform || navigator.platform || 'Browser'})
    });
    const result = await response.json();
    connected = response.ok;
    if (result.state === 'pending') {
      statusText('Awaiting ATHENA approval');
      note('A confirmation request is open on the computer running ATHENA.');
    } else if (result.state === 'denied') {
      statusText('Access denied','error');
      note('This device was not approved. Re-enable the controller in Preferences to request again.');
    } else if (result.state === 'approved') {
      approved = true;
      statusText('Connected','ready'); note('');
    } else {
      statusText('Unavailable','error');
      note(result.error || 'Unable to connect.');
    }
  } catch (_) {
    connected = false;
    approved = false;
    statusText('Disconnected','error');
    note('The presenter service is unreachable. Check its listening address and network.');
  }
}

function showClock(seconds) {
  const value = Math.max(0,Math.floor(Number(seconds) || 0));
  const h = Math.floor(value/3600);
  const m = Math.floor((value%3600)/60);
  const s = value%60;
  return (h ? `${String(h).padStart(2,'0')}:` : '') +
    `${String(m).padStart(2,'0')}:${String(s).padStart(2,'0')}`;
}

async function loadPicture(which, revision, allowed) {
  if (!allowed) return;
  try {
    // Load the protected image directly from our own origin. It carries the
    // admitted HttpOnly cookie automatically and satisfies img-src 'self'.
    // Avoid blob: URLs entirely: the old ATHENA CSP omitted blob: and Chrome
    // would fetch valid PNGs yet refuse to display them.
    const picture = new Image();
    picture.id = `${which}Image`;
    picture.alt = el(picture.id).alt;
    picture.draggable = false;
    picture.src = `/api/${which==='current'?'current':'next'}.png?version=${encodeURIComponent(revision)}`;
    // Decode off-DOM, then swap the already-decoded element in one operation.
    // Keep the previous raster intact if the request fails or becomes stale.
    await picture.decode();
    if (lastRevision !== revision) return;
    picture.classList.add('visible');
    el(picture.id).replaceWith(picture);
    el(which+'Placeholder').classList.add('hidden');
  } catch (_) { /* Preserve the previous raster until the next one arrives. */ }
}

function updateControls() {
  const active = approved && state.active;
  if (!active && motion) stopMotion();
  buttons.forEach(id => {el(id).disabled = !approved || (!state.active && id !== 'start');});
  el('start').disabled = !approved || state.active;
  el('first').disabled = !active || state.page <= 1;
  el('previous').disabled = !active || !(state.canPrevious ?? (state.page > 1));
  el('last').disabled = !active || state.page >= state.count;
  el('jumpPage').disabled = !active;
  el('seek').disabled = !active;
  el('seek').min = '1';
  el('seek').max = String(Math.max(1,state.count));
  el('seek').value = String(Math.max(1,state.page));
  el('fraction').textContent = active ? `${state.page} / ${state.count}` : '— / —';
  el('currentNumber').textContent = active ? `${state.page} / ${state.count}` : '—';
  el('nextNumber').textContent = active && state.page < state.count ? `${state.page+1}` : '—';
  el('slideLabel').textContent = !active ? 'Waiting for slideshow' :
    state.finished ? 'End of slideshow' : `Slide ${state.page} of ${state.count}`;
  el('elapsed').textContent = showClock(state.elapsedSeconds);
  const rehearsal = active && state.rehearsal;
  el('timerState').textContent = rehearsal ?
    `${state.timerPaused ? 'Paused' : 'Slide'} ${showClock(state.slideSeconds)}` :
    state.timerPaused ? 'Timer paused' : 'Elapsed';
  el('timerReset').textContent = rehearsal ? '↺ Restart slide' : '↺ Reset timer';
  el('stop').textContent = rehearsal ? 'Finish rehearsal' : 'End slideshow';
  el('timerPause').textContent = state.timerPaused ? '▶ Resume timer' : '⏸ Pause timer';
  el('black').textContent = state.black ? '□ Show slide' : '⬛ Black screen';
  el('black').classList.toggle('active',Boolean(state.black));
  el('laser').classList.toggle('active',laserEnabled);
  el('laser').setAttribute('aria-pressed',String(laserEnabled));
  el('gyro').disabled = !active || (motion && !motion.ready);
  el('gyro').classList.toggle('active',Boolean(motion?.ready));
  el('gyro').setAttribute('aria-pressed',String(Boolean(motion?.ready)));
  el('recenter').disabled = !active || !motion?.ready;
  el('pointerSurface').classList.toggle('laser-mode',laserEnabled && active);
}

async function refresh() {
  try {
    if (!connected) await connect();
    if (!connected) { updateControls(); return; }
    const response = await fetch('/api/status', {cache:'no-store',credentials:'same-origin'});
    const result = await response.json();
    if (response.ok && (result.state === 'pending' || result.state === 'denied')) {
      approved = false;
      statusText(result.state === 'pending' ? 'Awaiting ATHENA approval' : 'Access denied',
                 result.state === 'pending' ? '' : 'error');
      note(result.state === 'pending' ?
        'A confirmation request is open on the computer running ATHENA.' :
        'ATHENA denied this device access.');
      updateControls();
      return;
    }
    if (!response.ok) {
      approved = false;
      if (response.status === 401) connected = false;
      statusText(result.state === 'pending' ? 'Awaiting ATHENA approval' :
                 result.state === 'denied' ? 'Access denied' : 'Disconnected',
                 result.state === 'pending' ? '' : 'error');
      updateControls(); return;
    }
    approved = true;
    statusText('Connected','ready');
    note('');
    state = result;
    updateControls();
    if (result.revision !== lastRevision) {
      lastRevision = result.revision;
      if (!result.active || !result.hasCurrent) clearPicture('current');
      if (!result.active || !result.hasNext) clearPicture('next');
      if (result.active && result.hasCurrent)
        loadPicture('current',lastRevision,true);
      if (result.active && result.hasNext)
        loadPicture('next',lastRevision,true);
    }
  } catch (_) {
    connected = false;
    approved = false;
    statusText('Disconnected','error');
    note('Connection lost — reconnecting automatically.');
    updateControls();
  }
}

for (const id of ['first','previous','next','last'])
  el(id).addEventListener('click', () => send(id));
el('black').addEventListener('click', () => send('black'));
el('start').addEventListener('click', () => send('start'));
el('stop').addEventListener('click', () => send('end'));
el('timerPause').addEventListener('click', () => send('timer-pause'));
el('timerReset').addEventListener('click', () => send('timer-reset'));
el('seek').addEventListener('change', () => send('jump',{page:Number(el('seek').value)}));
el('jumpForm').addEventListener('submit', event => {
  event.preventDefault();
  const page = Number(el('jumpPage').value);
  if (Number.isInteger(page) && page>=1 && page<=state.count) {
    send('jump',{page}); el('jumpPage').blur();
  }
});
el('laser').addEventListener('click', () => {
  if (motion) stopMotion();
  laserEnabled = !laserEnabled;
  if (!laserEnabled) hideLaser();
  updateControls();
});

// Coalesce motion samples, but deliver the final position (or hide) in order.
async function flushPointer() {
  if (pointerBusy) return;
  pointerBusy = true;
  try {
    while (pendingPointer !== undefined) {
      if (pendingPointer !== null) {
        const delay = lastPointerSent + 65 - performance.now();
        if (delay > 0) await new Promise(resolve => setTimeout(resolve, delay));
      }
      const point = pendingPointer;
      pendingPointer = undefined;
      lastPointerSent = performance.now();
      const status = point ? await send('pointer',point) : await send('pointer-hide');
      if (status === 429 && point && pendingPointer === undefined && approved && state.active)
        pendingPointer = point;
    }
  } finally { pointerBusy = false; }
}
function hideLaser() {
  el('laserCursor').hidden = true;
  pendingPointer = null;
  flushPointer();
}
function showLaser(x,y) {
  const cursor = el('laserCursor');
  cursor.hidden = false;
  cursor.style.left = `${100*x}%`; cursor.style.top = `${100*y}%`;
  pendingPointer = {x,y};
  flushPointer();
}
const clamp = n => Math.min(1,Math.max(0,n));
function pointLaser(event) {
  if (!laserEnabled || !approved || !state.active) return;
  const rect = el('pointerSurface').getBoundingClientRect();
  showLaser(clamp((event.clientX-rect.left)/rect.width),clamp((event.clientY-rect.top)/rect.height));
}
el('pointerSurface').addEventListener('pointerdown', event => {
  if (laserEnabled) {
    event.preventDefault();
    el('pointerSurface').setPointerCapture(event.pointerId);
    pointLaser(event);
  }
});
el('pointerSurface').addEventListener('pointermove', pointLaser);
el('pointerSurface').addEventListener('pointerup', () => {
  if (laserEnabled) hideLaser();
});
el('pointerSurface').addEventListener('pointercancel', () => {
  if (laserEnabled) hideLaser();
});

function stopMotion() {
  if (!motion) return;
  clearTimeout(motion.sensorTimeout);
  window.removeEventListener('devicemotion',moveLaser);
  if (motion.ready) hideLaser();
  motion = null;
}
function recenter() {
  motion.x = motion.y = 0.5;
  motion.time = null;
  showLaser(motion.x,motion.y);
}
function moveLaser(event) {
  const rate = event.rotationRate;
  if (!motion?.ready || !Number.isFinite(rate?.alpha) || !Number.isFinite(rate.beta)) return;
  clearTimeout(motion.sensorTimeout);
  const dt = (event.timeStamp-motion.time)/1000;
  const first = motion.time === null;
  motion.time = event.timeStamp;
  if (first || dt <= 0 || dt > 0.2) return;
  // WebKit and Chromium report device X/Y rates as alpha/beta. Rotate
  // those into screen axes: pitch lifts the dot, roll steers it sideways.
  const angle = (screen.orientation?.angle ?? window.orientation ?? 0)*Math.PI/180;
  const cos = Math.cos(angle), sin = Math.sin(angle);
  const pitch = rate.alpha*cos - rate.beta*sin;
  const roll = rate.alpha*sin + rate.beta*cos;
  const image = el('currentImage');
  const aspect = image.naturalHeight ? image.naturalWidth/image.naturalHeight : 16/9;
  const gain = dt/65; // About 65 degrees of rotation traverses the slide.
  const x = clamp(motion.x + (Math.abs(roll) > 0.5 ? roll : 0)*gain);
  const y = clamp(motion.y - (Math.abs(pitch) > 0.5 ? pitch : 0)*gain*aspect);
  if (x !== motion.x || y !== motion.y) {
    motion.x = x; motion.y = y;
    showLaser(x,y);
  }
}
el('gyro').addEventListener('click', async () => {
  const notice = el('motionNotice');
  notice.textContent = '';
  if (motion) { stopMotion(); updateControls(); return; }
  if (!window.isSecureContext || !window.DeviceMotionEvent) {
    notice.textContent = !window.isSecureContext ? 'Motion laser requires HTTPS trusted by this phone.' :
      'This browser does not support motion input.';
    return;
  }
  const session = motion = {ready:false};
  updateControls();
  try {
    if (typeof DeviceMotionEvent.requestPermission === 'function' &&
        await DeviceMotionEvent.requestPermission() !== 'granted') throw new Error();
  } catch (_) {
    if (motion === session) {
      stopMotion(); updateControls();
      notice.textContent = 'Motion access was not granted. Touch laser is still available.';
    }
    return;
  }
  if (motion !== session) return;
  laserEnabled = false;
  motion.ready = true;
  recenter();
  window.addEventListener('devicemotion',moveLaser);
  motion.sensorTimeout = setTimeout(() => {
    stopMotion(); updateControls();
    notice.textContent = 'No gyroscope readings received. Touch laser is still available.';
  },2500);
  updateControls();
});
el('recenter').addEventListener('click',recenter);
document.addEventListener('visibilitychange', () => {
  if (document.hidden && motion) { stopMotion(); updateControls(); }
});

document.addEventListener('keydown', event => {
  if (['INPUT','TEXTAREA'].includes(document.activeElement?.tagName)) return;
  const map = {
    ArrowRight:'next',ArrowDown:'next',PageDown:'next',
    ArrowLeft:'previous',ArrowUp:'previous',PageUp:'previous',
    Home:'first',End:'last',' ':'next',Enter:'next'
  };
  if (event.key==='Escape') {event.preventDefault();send('end');}
  else if (map[event.key]) {event.preventDefault();send(map[event.key]);}
  else if (event.key.toLowerCase()==='b') {event.preventDefault();send('black');}
});

if ('serviceWorker' in navigator && window.isSecureContext)
  navigator.serviceWorker.register('/service-worker.js').catch(()=>{});
if (!window.isSecureContext)
  el('installHint').textContent = 'For installable PWA support on a phone, serve over HTTPS with a certificate trusted by that phone.';
setInterval(refresh,900);
refresh();
