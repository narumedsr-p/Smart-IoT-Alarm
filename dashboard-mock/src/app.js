/* Smart Alarm dashboard — mock-data demo (no cloud wiring yet, see docs T1.3).
   Day bitmask matches the device protocol: bit0=Mon ... bit6=Sun, 0 = ring once. */

const STORAGE_KEY = "smart-alarm-dashboard-v1";
const MAX_SLOTS = 4;
const DAY_SHORT = ["Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun"];
const DAY_FULL = ["Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun"];
const DISMISS_GRACE_MS = 6000;

const el = (id) => document.getElementById(id);

const heroSky = document.querySelector(".hero__sky");
const statusScene = el("statusScene");
const stars = el("stars");
const ambientFireflies = el("ambientFireflies");
const celestial = el("celestial");
const vCelestial = el("vCelestial");

const clockTimeEl = el("clockTime");
const clockSecEl = el("clockSec");
const clockDateEl = el("clockDate");
const statePillEl = el("statePill");
const statusSummaryEl = el("statusSummary");
const ringPanelEl = el("ringPanel");
const jarCountEl = el("jarCount");
const leavesEl = el("leaves");
const ringHintEl = el("ringHint");

const alarmsListEl = el("alarmsList");
const slotsHintEl = el("slotsHint");
const addAlarmBtn = el("addAlarmBtn");
const heroSetBtn = el("heroSetBtn");
const heroTestBtn = el("heroTestBtn");

const editPanel = el("editPanel");
const editBadge = el("editBadge");
const editTitle = el("editTitle");
const editName = el("editName");
const editTime = el("editTime");
const editWaveValue = el("editWaveValue");
const editWaveStepper = el("editWaveStepper");
const editDays = el("editDays");
const editCancelBtn = el("editCancelBtn");
const editSaveBtn = el("editSaveBtn");

const testWaveValue = el("testWaveValue");
const testStepper = el("testStepper");
const ringNowBtn = el("ringNowBtn");
const waveSimBtn = el("waveSimBtn");
const holdBtn = el("holdBtn");
const stopBtn = el("stopBtn");

const lastWakeText = el("lastWakeText");
const lastSkipText = el("lastSkipText");
const toastEl = el("toast");

/* ---------------- state ---------------- */

const device = {
  state: "IDLE",       // IDLE | ARMED | RINGING | DISMISSED
  ringingSlot: -1,      // -1 none, -2 test ring, else alarm slot index
  ringStartedAt: 0,
  waveTarget: 5,
  waveCount: 0,
  lastDismiss: null,    // {label, sec}
  lastSkipped: null,    // {label, at}
  dismissedUntil: 0,
  firedThisMinute: new Set(),
};

let alarms = loadAlarms();
let editingSlot = null;
let editDraft = null;
let testWaveTarget = 5;

function loadAlarms() {
  try {
    const raw = localStorage.getItem(STORAGE_KEY);
    if (raw) return JSON.parse(raw);
  } catch (e) { /* ignore corrupt storage */ }
  return [
    { slot: 0, time: "07:00:00", days: 31, waveTarget: 5, armed: true, label: "Morning class" },
    { slot: 1, time: "08:30:00", days: 96, waveTarget: 8, armed: false, label: "Weekend lie-in" },
  ];
}
function saveAlarms() { localStorage.setItem(STORAGE_KEY, JSON.stringify(alarms)); }

/* ---------------- helpers ---------------- */

function pad2(n) { return String(n).padStart(2, "0"); }
function todayBitIndex(date) { return (date.getDay() + 6) % 7; } // 0=Mon..6=Sun
function dayMatches(mask, date) { return mask === 0 ? true : (mask & (1 << todayBitIndex(date))) !== 0; }
function nextFreeSlot() {
  const used = new Set(alarms.map(a => a.slot));
  for (let s = 0; s < MAX_SLOTS; s++) if (!used.has(s)) return s;
  return -1;
}
function summarizeDays(mask) {
  if (mask === 0) return "Rings once";
  if (mask === 31) return "Weekdays";
  if (mask === 96) return "Weekends";
  if (mask === 127) return "Every day";
  const active = [];
  for (let i = 0; i < 7; i++) if (mask & (1 << i)) active.push(DAY_SHORT[i]);
  return active.join(", ");
}
function showToast(msg) {
  toastEl.textContent = msg;
  toastEl.classList.add("is-visible");
  clearTimeout(showToast._t);
  showToast._t = setTimeout(() => toastEl.classList.remove("is-visible"), 2200);
}

/* ---------------- scene (sky / sun / moon / ambience) ---------------- */

const SKY_KEYFRAMES = [
  { h: 0, top: "#1b2a52", bottom: "#2c3f6e", night: 1 },
  { h: 5, top: "#1b2a52", bottom: "#2c3f6e", night: 1 },
  { h: 6.5, top: "#cf8f6a", bottom: "#f6c37a", night: 0.3 },
  { h: 8, top: "#9fd3ea", bottom: "#cdeaf0", night: 0 },
  { h: 17, top: "#9fd3ea", bottom: "#cdeaf0", night: 0 },
  { h: 18.5, top: "#cf8f6a", bottom: "#f08a52", night: 0.3 },
  { h: 20, top: "#3b3f6e", bottom: "#5c4a73", night: 0.8 },
  { h: 24, top: "#1b2a52", bottom: "#2c3f6e", night: 1 },
];
const RING_SKY = { top: "#e08a4f", bottom: "#ffd27a", night: 0.1 };

function hexToRgb(hex) { const n = parseInt(hex.slice(1), 16); return [(n >> 16) & 255, (n >> 8) & 255, n & 255]; }
function rgbToHex([r, g, b]) { return "#" + [r, g, b].map(v => pad2(Math.round(v).toString(16))).join(""); }
function lerpColor(a, b, t) { const ca = hexToRgb(a), cb = hexToRgb(b); return rgbToHex(ca.map((v, i) => v + (cb[i] - v) * t)); }

function skyForHour(hourFrac) {
  for (let i = 0; i < SKY_KEYFRAMES.length - 1; i++) {
    const a = SKY_KEYFRAMES[i], b = SKY_KEYFRAMES[i + 1];
    if (hourFrac >= a.h && hourFrac <= b.h) {
      const t = (hourFrac - a.h) / (b.h - a.h);
      return { top: lerpColor(a.top, b.top, t), bottom: lerpColor(a.bottom, b.bottom, t), night: a.night + (b.night - a.night) * t };
    }
  }
  return SKY_KEYFRAMES[0];
}

function updateScene(now) {
  const hourFrac = now.getHours() + now.getMinutes() / 60;
  const sky = device.state === "RINGING" ? RING_SKY : skyForHour(hourFrac);

  document.documentElement.style.setProperty("--sky-top", sky.top);
  document.documentElement.style.setProperty("--sky-bottom", sky.bottom);
  document.documentElement.style.setProperty("--night", sky.night.toFixed(2));

  const x = 20 + (hourFrac / 24) * 60;
  const y = 48 - Math.sin((hourFrac / 24) * Math.PI) * 38;
  celestial.style.left = x + "%";
  celestial.style.top = Math.max(6, y) + "%";
  const isNight = sky.night > 0.55 && device.state !== "RINGING";
  celestial.classList.toggle("is-moon", isNight);
  vCelestial.classList.toggle("is-moon", isNight);
  document.getElementById("scene").classList.toggle("is-night-text", isNight);
}

function buildAmbience() {
  let starsHtml = "";
  for (let i = 0; i < 25; i++) {
    const left = Math.random() * 100, top = Math.random() * 55;
    const delay = (Math.random() * 3.4).toFixed(2);
    starsHtml += `<span style="left:${left}%;top:${top}%;animation-delay:${delay}s"></span>`;
  }
  stars.innerHTML = starsHtml;

  let fliesHtml = "";
  for (let i = 0; i < 10; i++) {
    const left = Math.random() * 100, top = 50 + Math.random() * 40;
    const dur = (3 + Math.random() * 3).toFixed(2), delay = (Math.random() * 3).toFixed(2);
    fliesHtml += `<div class="firefly" style="left:${left}%;top:${top}%;animation-duration:${dur}s,2.3s;animation-delay:${delay}s,${delay}s"></div>`;
  }
  ambientFireflies.innerHTML = fliesHtml;
}

/* ---------------- alarm state machine ---------------- */

function currentRingAlarm() {
  return device.ringingSlot >= 0 ? alarms.find(a => a.slot === device.ringingSlot) : null;
}

function startRinging(slot, waveTarget) {
  device.state = "RINGING";
  device.ringingSlot = slot;
  device.ringStartedAt = Date.now();
  device.waveCount = 0;
  device.waveTarget = waveTarget;
  ringHintEl.textContent = "";
  document.getElementById("scene").scrollIntoView({ behavior: "smooth", block: "start" });
  render();
}

function dismiss() {
  const alarm = currentRingAlarm();
  const label = alarm ? (alarm.label || `Alarm ${alarm.slot + 1}`) : "Test ring";
  const sec = Math.round((Date.now() - device.ringStartedAt) / 1000);
  device.lastDismiss = { label, sec };
  device.ringingSlot = -1;
  device.dismissedUntil = Date.now() + DISMISS_GRACE_MS;
  device.state = "DISMISSED";
  if (alarm && alarm.days === 0) alarm.armed = false; // one-shot auto-disarms, per device protocol
  saveAlarms();
  render();
}

function forceStop() {
  device.ringingSlot = -1;
  device.state = alarms.some(a => a.armed) ? "ARMED" : "IDLE";
  render();
}

function testRing() {
  if (device.ringingSlot >= 0 || device.ringingSlot === -2) { showToast("Already ringing — stop it first"); return; }
  startRinging(-2, testWaveTarget);
}

function tick() {
  const now = new Date();
  clockTimeEl.textContent = `${pad2(now.getHours())}:${pad2(now.getMinutes())}`;
  clockSecEl.textContent = `:${pad2(now.getSeconds())}`;
  clockDateEl.textContent = now.toLocaleDateString(undefined, { weekday: "long", day: "numeric", month: "long" });

  if (device.ringingSlot === -1 && device.state !== "DISMISSED") {
    const hhmm = `${pad2(now.getHours())}:${pad2(now.getMinutes())}`;
    const due = alarms.filter(a => a.armed && a.time.slice(0, 5) === hhmm && dayMatches(a.days, now));
    const unfired = due.filter(a => !device.firedThisMinute.has(`${a.slot}:${hhmm}`));
    if (unfired.length) {
      unfired.sort((a, b) => a.slot - b.slot);
      unfired.forEach(a => device.firedThisMinute.add(`${a.slot}:${hhmm}`));
      const [first, ...rest] = unfired;
      rest.forEach(a => {
        device.lastSkipped = { label: a.label || `Alarm ${a.slot + 1}`, at: hhmm };
        if (a.days === 0) a.armed = false; // one-shot auto-disarms whether dismissed or skipped, per device protocol
      });
      saveAlarms();
      startRinging(first.slot, first.waveTarget);
    }
    if (device.firedThisMinute.size > 200) device.firedThisMinute.clear();
  }

  if (device.state === "DISMISSED" && Date.now() > device.dismissedUntil) {
    device.state = alarms.some(a => a.armed) ? "ARMED" : "IDLE";
  } else if (device.ringingSlot === -1 && device.state !== "DISMISSED") {
    device.state = alarms.some(a => a.armed) ? "ARMED" : "IDLE";
  }

  updateScene(now);
  renderStatus();
}

/* ---------------- wave interaction (anti-cheat, mirrors the device FSM) ---------------- */

function handleWave() {
  if (device.state !== "RINGING") return;
  device.waveCount++;
  ringHintEl.textContent = "Nice wave!";
  renderStatus();
  if (device.waveCount >= device.waveTarget) dismiss();
}
function handleHoldCheat() {
  if (device.state !== "RINGING") return;
  ringHintEl.textContent = "Holding still doesn't count — wave instead!";
  const leaves = leavesEl.querySelectorAll(".leaf");
  leaves.forEach(l => { l.style.animation = "none"; void l.offsetWidth; l.style.animation = "shake 0.4s"; });
}

waveSimBtn.addEventListener("click", handleWave);
holdBtn.addEventListener("click", handleHoldCheat);
stopBtn.addEventListener("click", forceStop);
ringNowBtn.addEventListener("click", testRing);
heroTestBtn.addEventListener("click", () => document.getElementById("test").scrollIntoView({ behavior: "smooth" }));
heroSetBtn.addEventListener("click", () => {
  const slot = nextFreeSlot();
  if (slot === -1) { showToast("Max 4 alarms — delete one first"); return; }
  openEditor(slot);
  editPanel.scrollIntoView({ behavior: "smooth", block: "center" });
});

/* ---------------- rendering ---------------- */

function renderStatus() {
  const labels = { IDLE: "Idle", ARMED: "Armed", RINGING: "Ringing", DISMISSED: "Dismissed" };
  statePillEl.textContent = labels[device.state];
  statePillEl.dataset.state = device.state.toLowerCase();

  const isRinging = device.state === "RINGING";
  ringPanelEl.hidden = !isRinging;
  document.querySelectorAll(".alarm-card").forEach(card => {
    card.classList.toggle("is-ringing-card", isRinging && Number(card.dataset.slot) === device.ringingSlot);
  });

  if (isRinging) {
    jarCountEl.textContent = `${device.waveCount} of ${device.waveTarget} waves`;
    let leavesHtml = "";
    for (let i = 0; i < device.waveTarget; i++) leavesHtml += `<div class="leaf${i < device.waveCount ? " is-filled" : ""}"></div>`;
    leavesEl.innerHTML = leavesHtml;
  }

  const armedCount = alarms.filter(a => a.armed).length;
  let summary;
  if (isRinging) {
    const alarm = currentRingAlarm();
    const label = alarm ? (alarm.label || `Alarm ${alarm.slot + 1}`) : "Test alarm";
    summary = `${label} is ringing. Wave at the sensor to stop it.`;
  } else if (device.state === "DISMISSED" && device.lastDismiss) {
    summary = `Woke up in ${device.lastDismiss.sec}s. Back to sleep now.`;
  } else if (armedCount === 0) {
    summary = "No alarms set. Sleep as long as you like.";
  } else {
    const night = parseFloat(getComputedStyle(document.documentElement).getPropertyValue("--night") || "0");
    summary = night > 0.5 ? "Sleeping until the sun comes up." : "Watching the clock for you.";
  }
  statusSummaryEl.textContent = `${armedCount} of ${MAX_SLOTS} alarms on. ${summary}`;

  lastWakeText.textContent = device.lastDismiss ? `${device.lastDismiss.label} — ${device.lastDismiss.sec}s to wake` : "No wake-ups recorded yet";
  lastSkipText.textContent = device.lastSkipped ? `${device.lastSkipped.label} at ${device.lastSkipped.at}` : "None skipped yet";
}

function dayChipsHtml(mask, today) {
  return DAY_SHORT.map((label, i) => {
    const active = mask !== 0 && (mask & (1 << i));
    return `<span class="day-chip${active ? " is-active" : ""}">${label[0]}</span>`;
  }).join("");
}

function alarmCardHtml(alarm) {
  const [hh, mm] = alarm.time.split(":");
  return `
    <article class="alarm-card${alarm.armed ? "" : " is-off"}" data-slot="${alarm.slot}">
      <div class="alarm-card__hole"></div>
      <div class="alarm-card__top">
        <span class="num-badge">${alarm.slot + 1}</span>
        <span class="alarm-card__name">${(alarm.label || "Alarm").replace(/</g, "&lt;")}</span>
        <label class="toggle">
          <input type="checkbox" data-slot="${alarm.slot}" data-action="toggle-armed" ${alarm.armed ? "checked" : ""} />
          <span class="toggle__track"></span>
        </label>
      </div>
      <div class="alarm-card__time">${hh}:${mm}<span class="ss">:00</span></div>
      <div class="days-row">${dayChipsHtml(alarm.days)}</div>
      <p class="alarm-card__summary">${summarizeDays(alarm.days)} · ${alarm.waveTarget} wave${alarm.waveTarget === 1 ? "" : "s"} to stop</p>
      <hr class="dashed" />
      <span class="pill-sync${alarm.armed ? "" : " is-off"}">${alarm.armed ? "Synced to clock" : "Off"}</span>
      <div class="alarm-card__actions">
        <button type="button" class="icon-btn" data-action="edit" data-slot="${alarm.slot}" title="Edit">
          <svg viewBox="0 0 24 24"><path d="M12 20h9"/><path d="M16.5 3.5a2.1 2.1 0 0 1 3 3L7 19l-4 1 1-4Z"/></svg>
        </button>
        <button type="button" class="icon-btn icon-btn--danger" data-action="delete" data-slot="${alarm.slot}" title="Delete">
          <svg viewBox="0 0 24 24"><path d="M3 6h18M8 6V4a2 2 0 0 1 2-2h4a2 2 0 0 1 2 2v2m3 0-1 14a2 2 0 0 1-2 2H7a2 2 0 0 1-2-2L4 6h16Z"/></svg>
        </button>
      </div>
    </article>
  `;
}

function emptySlotHtml(slot) {
  return `
    <article class="alarm-card alarm-card--empty" data-slot="${slot}">
      <span class="num-badge num-badge--outline">${slot + 1}</span>
      <p>Slot ${slot + 1} is empty</p>
      <button type="button" class="btn btn--outline-dark" data-action="new" data-slot="${slot}">Set this alarm</button>
    </article>
  `;
}

function render() {
  alarms.sort((a, b) => a.slot - b.slot);
  const used = new Set(alarms.map(a => a.slot));
  let html = "";
  for (let s = 0; s < MAX_SLOTS; s++) {
    const alarm = alarms.find(a => a.slot === s);
    html += alarm ? alarmCardHtml(alarm) : emptySlotHtml(s);
  }
  alarmsListEl.innerHTML = html;
  addAlarmBtn.disabled = used.size >= MAX_SLOTS;
  slotsHintEl.textContent = `${used.size} of ${MAX_SLOTS} slots used. New alarms take the lowest free slot.`;
  renderEditPanel();
  renderStatus();
}

/* ---------------- edit panel ---------------- */

function openEditor(slot) {
  const existing = alarms.find(a => a.slot === slot);
  editingSlot = slot;
  editDraft = existing
    ? { ...existing }
    : { slot, time: "07:00:00", days: 0, waveTarget: 5, armed: true, label: "" };
  render();
}
function closeEditor() { editingSlot = null; editDraft = null; render(); }

function renderEditPanel() {
  if (editingSlot === null) { editPanel.hidden = true; return; }
  editPanel.hidden = false;
  const isNew = !alarms.some(a => a.slot === editingSlot);
  editBadge.textContent = editingSlot + 1;
  editTitle.textContent = isNew ? `New alarm ${editingSlot + 1}` : `Edit alarm ${editingSlot + 1}`;
  editName.value = editDraft.label;
  editTime.value = editDraft.time.slice(0, 5);
  editWaveValue.textContent = editDraft.waveTarget;
  editDays.innerHTML = DAY_FULL.map((label, i) => {
    const active = editDraft.days !== 0 && (editDraft.days & (1 << i));
    return `<button type="button" class="day-pill${active ? " is-active" : ""}" data-bit="${i}">${label}</button>`;
  }).join("");
}

editDays.addEventListener("click", (e) => {
  const btn = e.target.closest(".day-pill");
  if (!btn) return;
  editDraft.days ^= (1 << Number(btn.dataset.bit));
  renderEditPanel();
});
editWaveStepper.addEventListener("click", (e) => {
  const btn = e.target.closest("button[data-step]");
  if (!btn) return;
  editDraft.waveTarget = Math.min(20, Math.max(1, editDraft.waveTarget + Number(btn.dataset.step)));
  renderEditPanel();
});
editCancelBtn.addEventListener("click", closeEditor);
editSaveBtn.addEventListener("click", () => {
  const [hh, mm] = editTime.value ? editTime.value.split(":") : ["07", "00"];
  editDraft.time = `${pad2(Number(hh))}:${pad2(Number(mm))}:00`;
  editDraft.label = editName.value.trim() || `Alarm ${editingSlot + 1}`;
  const idx = alarms.findIndex(a => a.slot === editingSlot);
  if (idx >= 0) alarms[idx] = editDraft; else alarms.push(editDraft);
  saveAlarms();
  showToast("Saved and sent to clock");
  closeEditor();
});

testStepper.addEventListener("click", (e) => {
  const btn = e.target.closest("button[data-step]");
  if (!btn) return;
  testWaveTarget = Math.min(20, Math.max(1, testWaveTarget + Number(btn.dataset.step)));
  testWaveValue.textContent = testWaveTarget;
});

/* ---------------- event delegation (alarm cards) ---------------- */

alarmsListEl.addEventListener("click", (e) => {
  const btn = e.target.closest("button[data-action]");
  if (!btn) return;
  const slot = Number(btn.dataset.slot);
  const action = btn.dataset.action;

  if (action === "edit" || action === "new") {
    openEditor(slot);
    editPanel.scrollIntoView({ behavior: "smooth", block: "center" });
  } else if (action === "delete") {
    const alarm = alarms.find(a => a.slot === slot);
    const label = alarm ? (alarm.label || `Alarm ${slot + 1}`) : `Alarm ${slot + 1}`;
    if (!confirm(`Delete "${label}"? This can't be undone.`)) return;
    alarms = alarms.filter(a => a.slot !== slot);
    if (device.ringingSlot === slot) forceStop();
    if (editingSlot === slot) closeEditor();
    saveAlarms();
    render();
  }
});

alarmsListEl.addEventListener("change", (e) => {
  if (e.target.dataset.action !== "toggle-armed") return;
  const slot = Number(e.target.dataset.slot);
  const alarm = alarms.find(a => a.slot === slot);
  alarm.armed = e.target.checked;
  saveAlarms();
  render();
});

addAlarmBtn.addEventListener("click", () => {
  const slot = nextFreeSlot();
  if (slot === -1) { showToast("Max 4 alarms — delete one first"); return; }
  openEditor(slot);
  editPanel.scrollIntoView({ behavior: "smooth", block: "center" });
});


/* ---------------- boot ---------------- */

buildAmbience();
render();
updateScene(new Date());
tick();
setInterval(tick, 1000);
