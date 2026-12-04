/* Smart Alarm dashboard — wired to the real cloud shadow via cloud.js.
   Day bitmask matches the device protocol: bit0=Mon ... bit6=Sun, 0 = ring once.
   The STM32 is the only thing that ever decides an alarm is ringing — this file
   just reflects `reported` and writes UI actions to `desired`. */

const MAX_SLOTS = 4;
const DAY_SHORT = ["Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun"];
const DAY_FULL = ["Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun"];
const DISMISS_BANNER_MS = 6000; // how long to keep the "woke up" summary on screen
const ONLINE_TIMEOUT_MS = 15000; // last_seen older than this = offline

const el = (id) => document.getElementById(id);

const heroSky = document.querySelector(".hero__sky");
const statusScene = el("statusScene");
const stars = el("stars");
const ambientFireflies = el("ambientFireflies");
const celestial = el("celestial");
const vCelestial = el("vCelestial");

const clockDisplayEl = el("clockDisplay");
const clockTimeEl = el("clockTime");
const clockSecEl = el("clockSec");
const clockDateEl = el("clockDate");
const clockSourceTagEl = el("clockSourceTag");
const statePillEl = el("statePill");
const statusSummaryEl = el("statusSummary");
const ringPanelEl = el("ringPanel");
const jarCountEl = el("jarCount");
const leavesEl = el("leaves");
const onlineStatusEl = el("onlineStatus");
const onlineStatusLabelEl = onlineStatusEl.querySelector(".pill-dark__label");

const alarmsListEl = el("alarmsList");
const slotsHintEl = el("slotsHint");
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
const stopBtn = el("stopBtn");

const lastWakeText = el("lastWakeText");
const lastSkipText = el("lastSkipText");
const toastEl = el("toast");

/* ---------------- state ---------------- */

let shadow = { desired: {}, reported: {} }; // latest poll result, the only source of truth
let loaded = false;
let lastAlarmsHtml = ""; // last string we actually wrote to alarmsListEl, see render()
let lastDismissSeen = null; // last reported.last_dismiss we've already reacted to
let dismissBannerUntil = 0; // Date.now() timestamp; show the "woke up" summary until then

// rtc_time only changes every ~5s at best (the real heartbeat rate), but the
// clock should still tick every second in between — same idea as an RTC
// ticking locally between NTP corrections. Re-anchor only when the device
// actually reports a new value, not on every 2s poll that repeats the same one.
let rtcBaseSeconds = null;
let rtcBaseReceivedAt = 0;
let lastRtcTimeString = null;

let editingSlot = null;
let editDraft = null;
let testWaveTarget = 5;

/* ---------------- helpers ---------------- */

function pad2(n) { return String(n).padStart(2, "0"); }
function todayBitIndex(date) { return (date.getDay() + 6) % 7; } // 0=Mon..6=Sun
function dayMatches(mask, date) { return mask === 0 ? true : (mask & (1 << todayBitIndex(date))) !== 0; }

function desiredAlarmsList() {
  const alarms = shadow.desired.alarms || {};
  return Object.keys(alarms)
    .map((key) => {
      const a = alarms[key];
      return { slot: Number(key), time: a.time, days: a.days, waveTarget: a.wave_target, armed: a.armed, label: a.label, exists: a.exists };
    })
    .filter((a) => a.exists === true)
    .sort((a, b) => a.slot - b.slot);
}

function nextFreeSlot() {
  const used = new Set(desiredAlarmsList().map((a) => a.slot));
  for (let s = 0; s < MAX_SLOTS; s++) if (!used.has(s)) return s;
  return -1;
}

function labelForSlot(slot) {
  const alarm = desiredAlarmsList().find((a) => a.slot === slot);
  return (alarm && alarm.label) || `Alarm ${slot + 1}`;
}

function isConfirmed(alarm) {
  const reported = (shadow.reported.alarms || {})[alarm.slot];
  if (!reported) return false;
  return reported.time === alarm.time && reported.days === alarm.days
    && reported.wave_target === alarm.waveTarget && reported.armed === alarm.armed;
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

function isRingingNow() { return (shadow.reported.ring_slot ?? -1) !== -1; }

function updateScene(now) {
  const hourFrac = now.getHours() + now.getMinutes() / 60;
  const ringing = isRingingNow();
  const sky = ringing ? RING_SKY : skyForHour(hourFrac);

  document.documentElement.style.setProperty("--sky-top", sky.top);
  document.documentElement.style.setProperty("--sky-bottom", sky.bottom);
  document.documentElement.style.setProperty("--night", sky.night.toFixed(2));

  const x = 20 + (hourFrac / 24) * 60;
  const y = 48 - Math.sin((hourFrac / 24) * Math.PI) * 38;
  celestial.style.left = x + "%";
  celestial.style.top = Math.max(6, y) + "%";
  const isNight = sky.night > 0.55 && !ringing;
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

/* ---------------- cloud sync ---------------- */

function onShadowUpdate(newShadow) {
  const firstLoad = !loaded;
  shadow = newShadow;
  if (shadow.reported.rtc_time && shadow.reported.rtc_time !== lastRtcTimeString) {
    lastRtcTimeString = shadow.reported.rtc_time;
    const [hh, mm, ss] = lastRtcTimeString.split(":").map(Number);
    rtcBaseSeconds = hh * 3600 + mm * 60 + ss;
    rtcBaseReceivedAt = Date.now();
  }
  if (firstLoad) {
    // don't treat a dismiss from before this page loaded as a fresh event
    lastDismissSeen = shadow.reported.last_dismiss || null;
    loaded = true;
  } else {
    const ld = shadow.reported.last_dismiss;
    if (ld && (!lastDismissSeen || ld.slot !== lastDismissSeen.slot || ld.sec !== lastDismissSeen.sec)) {
      lastDismissSeen = ld;
      dismissBannerUntil = Date.now() + DISMISS_BANNER_MS;
    }
  }
  render();
}

async function refreshNow() {
  try { onShadowUpdate(await Cloud.getShadow()); } catch (e) { console.error("refresh failed:", e); }
}

async function writeAndRefresh(action, okMessage) {
  try {
    await action();
    if (okMessage) showToast(okMessage);
    await refreshNow();
    return true;
  } catch (e) {
    showToast("Couldn't reach the clock — try again");
    return false;
  }
}

/* ---------------- top controls ---------------- */

// Stop music only cancels a *test* ring (ring_slot -2). A real alarm (0-3)
// has no app-side stop — the whole point of the device is that you have to
// get up and wave at the sensor; a web button to silence it would defeat that.
stopBtn.addEventListener("click", () => {
  if ((shadow.reported.ring_slot ?? -1) !== -2) return;
  const nextNonce = (shadow.desired.test_cancel || 0) + 1;
  writeAndRefresh(() => Cloud.cancelTestRing(nextNonce), "Test ring stopped");
});
ringNowBtn.addEventListener("click", () => {
  if ((shadow.reported.ring_slot ?? -1) !== -1) { showToast("Already ringing — stop it first"); return; }
  const nextNonce = (shadow.desired.test_ring || 0) + 1;
  writeAndRefresh(() => Cloud.ringTestNow(nextNonce, testWaveTarget));
});
heroTestBtn.addEventListener("click", () => document.getElementById("test").scrollIntoView({ behavior: "smooth" }));
heroSetBtn.addEventListener("click", () => {
  if (!loaded) { showToast("Still loading from the clock — try again in a moment"); return; }
  const slot = nextFreeSlot();
  if (slot === -1) { showToast("Max 4 alarms — delete one first"); return; }
  openEditor(slot);
  editPanel.scrollIntoView({ behavior: "smooth", block: "center" });
});

/* ---------------- rendering ---------------- */

function renderOnlineStatus() {
  const lastSeen = shadow.reported.last_seen;
  const online = loaded && lastSeen && (Date.now() - lastSeen * 1000 < ONLINE_TIMEOUT_MS);
  onlineStatusEl.classList.toggle("is-offline", !online);
  onlineStatusLabelEl.textContent = online ? "Clock online" : "Clock offline";

  // only grey out the clock face once it's actually showing a (possibly stale)
  // rtc_time — the browser-time fallback before first load is genuinely live,
  // nothing stale about it
  const showingRtc = Boolean(shadow.reported.rtc_time);
  clockDisplayEl.classList.toggle("is-stale", showingRtc && !online);
}

function renderStatus() {
  const reported = shadow.reported;
  const ringSlot = reported.ring_slot ?? -1;
  const ringing = ringSlot !== -1;
  const showingDismissBanner = !ringing && Date.now() < dismissBannerUntil;
  const armedCount = desiredAlarmsList().filter((a) => a.armed).length;

  const pillState = ringing ? "ringing" : showingDismissBanner ? "dismissed" : armedCount > 0 ? "armed" : "idle";
  const labels = { idle: "Idle", armed: "Armed", ringing: "Ringing", dismissed: "Dismissed" };
  statePillEl.textContent = labels[pillState];
  statePillEl.dataset.state = pillState;

  ringPanelEl.hidden = !ringing;
  stopBtn.hidden = ringSlot !== -2; // only a test ring can be stopped from the app
  document.querySelectorAll(".alarm-card").forEach((card) => {
    card.classList.toggle("is-ringing-card", ringing && Number(card.dataset.slot) === ringSlot);
  });

  if (ringing) {
    const waveTarget = ringSlot === -2 ? (shadow.desired.test_waves || 1)
      : (desiredAlarmsList().find((a) => a.slot === ringSlot)?.waveTarget || 1);
    const waveCount = reported.wave_count || 0;
    jarCountEl.textContent = `${waveCount} of ${waveTarget} waves`;
    let leavesHtml = "";
    for (let i = 0; i < waveTarget; i++) leavesHtml += `<div class="leaf${i < waveCount ? " is-filled" : ""}"></div>`;
    leavesEl.innerHTML = leavesHtml;
  }

  let summary;
  if (!loaded) {
    summary = "Loading status from the clock…";
  } else if (ringing) {
    const label = ringSlot === -2 ? "Test alarm" : labelForSlot(ringSlot);
    summary = `${label} is ringing. Wave at the sensor to stop it.`;
  } else if (showingDismissBanner && reported.last_dismiss) {
    summary = `${labelForSlot(reported.last_dismiss.slot)} — woke up in ${reported.last_dismiss.sec}s.`;
  } else if (armedCount === 0) {
    summary = "No alarms set. Sleep as long as you like.";
  } else {
    const night = parseFloat(getComputedStyle(document.documentElement).getPropertyValue("--night") || "0");
    summary = night > 0.5 ? "Sleeping until the sun comes up." : "Watching the clock for you.";
  }
  statusSummaryEl.textContent = loaded ? `${armedCount} of ${MAX_SLOTS} alarms on. ${summary}` : summary;

  lastWakeText.textContent = reported.last_dismiss
    ? `${labelForSlot(reported.last_dismiss.slot)} — ${reported.last_dismiss.sec}s to wake`
    : "No wake-ups recorded yet";
  lastSkipText.textContent = reported.last_skipped && reported.last_skipped.slot >= 0
    ? `${labelForSlot(reported.last_skipped.slot)} at ${reported.last_skipped.at}`
    : "None skipped yet";

  renderOnlineStatus();
}

function dayChipsHtml(mask) {
  return DAY_SHORT.map((label, i) => {
    const active = mask !== 0 && (mask & (1 << i));
    return `<span class="day-chip${active ? " is-active" : ""}">${label[0]}</span>`;
  }).join("");
}

function alarmCardHtml(alarm) {
  const [hh, mm] = alarm.time.split(":");
  const confirmed = isConfirmed(alarm);
  const pillClass = !alarm.armed ? "is-off" : confirmed ? "" : "is-pending";
  const pillText = !alarm.armed ? "Off" : confirmed ? "Synced to clock" : "Not confirmed yet";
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
      <span class="pill-sync${pillClass ? " " + pillClass : ""}">${pillText}</span>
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
      <button type="button" class="btn btn--outline-dark" data-action="new" data-slot="${slot}" ${loaded ? "" : "disabled"}>Set this alarm</button>
    </article>
  `;
}

function render() {
  const list = desiredAlarmsList();
  const used = new Set(list.map((a) => a.slot));
  let html = "";
  for (let s = 0; s < MAX_SLOTS; s++) {
    const alarm = list.find((a) => a.slot === s);
    html += alarm ? alarmCardHtml(alarm) : emptySlotHtml(s);
  }
  // skip the DOM write when nothing actually changed — .alarm-card has a pop-in
  // CSS animation that replays every time its element is recreated, so writing
  // the same html every 2s poll made the cards visibly bounce for no reason.
  // Compare against the string we last *set* (not alarmsListEl.innerHTML read
  // back — the browser re-serializes attributes, so that comparison never matches).
  if (html !== lastAlarmsHtml) { alarmsListEl.innerHTML = html; lastAlarmsHtml = html; }
  slotsHintEl.textContent = loaded
    ? `${used.size} of ${MAX_SLOTS} slots used. New alarms take the lowest free slot.`
    : "Loading from the clock…";
  renderEditPanel();
  renderStatus();
}

/* ---------------- edit panel ---------------- */

function openEditor(slot) {
  const existing = desiredAlarmsList().find((a) => a.slot === slot);
  editingSlot = slot;
  editDraft = existing
    ? { ...existing }
    : { slot, time: "07:00:00", days: 0, waveTarget: 5, armed: true, label: "" };
  render();
  // set once on open only — renderEditPanel() must not touch these while the
  // user is typing (it also runs on every 2s cloud poll while the editor is open)
  editName.value = editDraft.label || "";
  editTime.value = editDraft.time.slice(0, 5);
}
function closeEditor() { editingSlot = null; editDraft = null; render(); }

function renderEditPanel() {
  if (editingSlot === null) { editPanel.hidden = true; return; }
  editPanel.hidden = false;
  const isNew = !desiredAlarmsList().some((a) => a.slot === editingSlot);
  editBadge.textContent = editingSlot + 1;
  editTitle.textContent = isNew ? `New alarm ${editingSlot + 1}` : `Edit alarm ${editingSlot + 1}`;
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
editSaveBtn.addEventListener("click", async () => {
  const [hh, mm] = editTime.value ? editTime.value.split(":") : ["07", "00"];
  editDraft.time = `${pad2(Number(hh))}:${pad2(Number(mm))}:00`;
  editDraft.label = editName.value.trim() || `Alarm ${editingSlot + 1}`;
  const ok = await writeAndRefresh(() => Cloud.saveAlarm(editDraft), "Saved and sent to clock");
  if (ok) closeEditor();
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
    const label = labelForSlot(slot);
    if (!confirm(`Delete "${label}"? This can't be undone.`)) return;
    writeAndRefresh(() => Cloud.deleteAlarm(slot)).then((ok) => {
      if (ok && editingSlot === slot) closeEditor();
    });
  }
});

alarmsListEl.addEventListener("change", (e) => {
  if (e.target.dataset.action !== "toggle-armed") return;
  const slot = Number(e.target.dataset.slot);
  const checked = e.target.checked;
  writeAndRefresh(() => Cloud.setArmed(slot, checked)).then((ok) => {
    if (!ok) e.target.checked = !checked; // revert optimistic toggle on failure
  });
});

/* ---------------- clock face (decorative; independent of cloud polling) ---------------- */

let clockLastTotal = null; // monotonic guard so the face never ticks backwards

function updateClockFace() {
  const now = new Date();
  // Only trust the device clock while the device is online. Once it goes
  // offline, reported.rtc_time is frozen at its last value, so fall back to
  // local time instead of ticking on from a stale reading.
  const lastSeen = shadow.reported.last_seen;
  const deviceOnline = lastSeen && (Date.now() - lastSeen * 1000 < ONLINE_TIMEOUT_MS);
  if (rtcBaseSeconds !== null && deviceOnline) {
    const elapsed = Math.floor((Date.now() - rtcBaseReceivedAt) / 1000);
    let total = (rtcBaseSeconds + elapsed) % 86400;
    // rtc_time has 1s granularity + variable poll lag, so a fresh STA can nudge
    // the interpolated value a few seconds either way (esp. when the poll rate
    // changes between idle and ringing). Keep the visible clock smooth: never
    // tick backwards, and catch up forwards gently (<=2s/tick) instead of
    // jumping. A big delta (midnight wrap / resync) still snaps.
    if (clockLastTotal !== null) {
      const diff = total - clockLastTotal;
      if (diff > 0 && diff <= 5) total = clockLastTotal + Math.min(diff, 2);
      else if (diff < 0 && diff > -5) total = clockLastTotal;
    }
    clockLastTotal = total;
    const hh = Math.floor(total / 3600), mm = Math.floor((total % 3600) / 60), ss = total % 60;
    clockTimeEl.textContent = `${pad2(hh)}:${pad2(mm)}`;
    clockSecEl.textContent = `:${pad2(ss)}`;
  } else {
    clockLastTotal = null; // forget device time; re-sync cleanly when it's back
    clockTimeEl.textContent = `${pad2(now.getHours())}:${pad2(now.getMinutes())}`;
    clockSecEl.textContent = `:${pad2(now.getSeconds())}`;
  }
  clockSourceTagEl.textContent = (rtcBaseSeconds !== null && deviceOnline) ? "" : "(local)";
  clockDateEl.textContent = now.toLocaleDateString(undefined, { weekday: "long", day: "numeric", month: "long" });
  updateScene(now);
  renderStatus(); // keeps the dismiss-banner countdown and online badge fresh between polls
}

/* ---------------- boot ---------------- */

buildAmbience();
updateScene(new Date());
updateClockFace();
render(); // shows the 4 empty slots immediately, before the first poll lands
setInterval(updateClockFace, 1000);
Cloud.startPolling(onShadowUpdate, 2000);
