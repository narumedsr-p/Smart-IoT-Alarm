#!/usr/bin/env node
/* Stand-in for the real ESP32 + STM32 firmware while it isn't written yet.
   Reads `desired`, writes `reported` directly against NETPIE, using the
   same NETPIE_CLIENT_ID/TOKEN as server/.env (run this INSTEAD of the real
   ESP32, never at the same time — same identity, same session conflict
   problem discussed for the dashboard proxy).

   Minimal on purpose: heartbeat, alarm echo, test-ring, real scheduled
   alarms (time+day match, one-shot disarm, collision/skip), and an
   interactive "wave" — press Enter once per simulated hand wave while
   something is ringing. No wave-timing anti-cheat FSM, no retry/NAK. */
'use strict';
const fs = require('fs');
const path = require('path');
const readline = require('readline');

function loadEnv(file) {
  if (!fs.existsSync(file)) return;
  for (const line of fs.readFileSync(file, 'utf8').split('\n')) {
    const trimmed = line.trim();
    if (!trimmed || trimmed.startsWith('#')) continue;
    const eq = trimmed.indexOf('=');
    if (eq === -1) continue;
    const key = trimmed.slice(0, eq).trim();
    if (!(key in process.env)) process.env[key] = trimmed.slice(eq + 1).trim();
  }
}
loadEnv(path.join(__dirname, '.env'));

const { NETPIE_CLIENT_ID, NETPIE_TOKEN } = process.env;
if (!NETPIE_CLIENT_ID || !NETPIE_TOKEN) {
  console.error('Missing NETPIE_CLIENT_ID / NETPIE_TOKEN — copy server/.env.example to server/.env and fill them in.');
  process.exit(1);
}
const AUTH = `Device ${NETPIE_CLIENT_ID}:${NETPIE_TOKEN}`;
const SHADOW_URL = 'https://api.netpie.io/v2/device/shadow/data';

async function getShadow() {
  const res = await fetch(SHADOW_URL, { headers: { Authorization: AUTH } });
  if (!res.ok) throw new Error(`GET failed: ${res.status}`);
  const data = (await res.json()).data || {};
  return { desired: data.desired || {}, reported: data.reported || {} };
}
async function patchReported(reportedPartial) {
  const res = await fetch(SHADOW_URL, {
    method: 'PUT',
    headers: { Authorization: AUTH, 'Content-Type': 'application/json' },
    body: JSON.stringify({ data: { reported: reportedPartial } }),
  });
  if (!res.ok) throw new Error(`PUT failed: ${res.status}`);
}
async function patchDesired(desiredPartial) {
  const res = await fetch(SHADOW_URL, {
    method: 'PUT',
    headers: { Authorization: AUTH, 'Content-Type': 'application/json' },
    body: JSON.stringify({ data: { desired: desiredPartial } }),
  });
  if (!res.ok) throw new Error(`PUT failed: ${res.status}`);
}

function pad2(n) { return String(n).padStart(2, '0'); }
function nowHms() {
  const d = new Date();
  return `${pad2(d.getHours())}:${pad2(d.getMinutes())}:${pad2(d.getSeconds())}`;
}
function todayBitIndex(d) { return (d.getDay() + 6) % 7; } // 0=Mon..6=Sun
function dayMatches(mask, d) { return mask === 0 ? true : (mask & (1 << todayBitIndex(d))) !== 0; }
function timeStringToSeconds(t) { const [hh, mm, ss] = t.split(':').map(Number); return hh * 3600 + mm * 60 + ss; }
function nowSecondsSinceMidnight() { const d = new Date(); return d.getHours() * 3600 + d.getMinutes() * 60 + d.getSeconds(); }

// NETPIE's GET doesn't give monotonic reads after our own PUT — confirmed by
// direct repro: a rapid sequence of GETs right after a write showed the new
// value, then flipped back to the old one, then back again. Looks like
// requests landing on different backend replicas with independent replication
// lag, not a simple "stale for N seconds then settled" delay. So a single
// matching read isn't trustworthy; require several in a row before believing it.
async function waitUntilDesiredArmedIs(slot, expectedArmed, { requiredConsecutive = 3, maxWaitMs = 10000 } = {}) {
  const start = Date.now();
  let consecutive = 0;
  while (Date.now() - start < maxWaitMs) {
    const { desired } = await getShadow();
    if ((desired.alarms || {})[slot]?.armed === expectedArmed) {
      consecutive++;
      if (consecutive >= requiredConsecutive) return true;
    } else {
      consecutive = 0;
    }
    await new Promise((r) => setTimeout(r, 400));
  }
  return false;
}

let lastHeartbeatAt = 0;
const lastEchoed = {}; // slot -> JSON of the alarm fields we last echoed into reported
let ringing = null; // { kind: 'test'|'alarm', slot, waveTarget, waveCount, startedAt, timer? }
let lastTestRing;
let lastTestCancel;
let prevDesired = null; // for change-diff logging
const firedThisMinute = new Set(); // "slot:hhmm", stops the same minute re-firing

/* ---------------- change-diff logging: what did the web client just do? ---------------- */

function logDesiredChanges(before, after) {
  const beforeAlarms = before.alarms || {};
  const afterAlarms = after.alarms || {};
  for (const slot of new Set([...Object.keys(beforeAlarms), ...Object.keys(afterAlarms)])) {
    const b = beforeAlarms[slot];
    const a = afterAlarms[slot];
    if ((!b || !b.exists) && a && a.exists) console.log(`[web] slot ${slot} created: ${a.time} days=${a.days} waves=${a.wave_target}`);
    else if (b && b.exists && (!a || !a.exists)) console.log(`[web] slot ${slot} deleted`);
    else if (b && a && b.armed !== a.armed) console.log(`[web] slot ${slot} armed -> ${a.armed}`);
    else if (b && a && JSON.stringify(b) !== JSON.stringify(a)) console.log(`[web] slot ${slot} edited: ${a.time} days=${a.days} waves=${a.wave_target}`);
  }
  if (before.test_ring !== after.test_ring) console.log(`[web] Ring now clicked (test_ring -> ${after.test_ring})`);
  if (before.test_cancel !== after.test_cancel) console.log(`[web] Stop clicked during test ring (test_cancel -> ${after.test_cancel})`);
}

/* ---------------- ringing (shared by test-ring and real scheduled alarms) ---------------- */

function printRingingBanner() {
  const who = ringing.kind === 'test' ? 'TEST RING' : `ALARM slot ${ringing.slot}`;
  console.log('');
  console.log(`>>> ${who} — need ${ringing.waveTarget} waves. Press Enter here for each simulated wave. <<<`);
}

async function startRinging(kind, slot, waveTarget) {
  ringing = { kind, slot, waveTarget, waveCount: 0, startedAt: Date.now() };
  await patchReported({ state: 'RINGING', ring_slot: kind === 'test' ? -2 : slot, wave_count: 0 });
  console.log(kind === 'test' ? '[test ring] started' : `[alarm] slot ${slot} started ringing`);
  printRingingBanner();
}

async function dismissRinging() {
  const { kind, slot, startedAt } = ringing;
  const sec = Math.round((Date.now() - startedAt) / 1000);
  ringing = null;
  if (kind === 'test') {
    await patchReported({ state: 'ARMED', ring_slot: -1, wave_count: 0 });
    console.log('[test ring] dismissed\n');
    return;
  }
  await patchReported({ state: 'ARMED', ring_slot: -1, wave_count: 0, last_dismiss: { slot, sec } });
  console.log(`[alarm] slot ${slot} dismissed after ${sec}s\n`);

  const { desired } = await getShadow();
  const alarm = (desired.alarms || {})[slot];
  if (alarm && alarm.days === 0) {
    await patchDesired({ alarms: { [slot]: { armed: false } } });
    await patchReported({ alarms: { [slot]: { armed: false } } });
    console.log(`[alarm] slot ${slot} was one-shot — disarmed itself`);
  }
}

async function skipDueAlarm(slot) {
  const hhmm = nowHms().slice(0, 5);
  await patchReported({ last_skipped: { slot: Number(slot), at: hhmm } });
  console.log(`[alarm] slot ${slot} came due but something else is ringing — skipped`);
}

/* ---------------- main poll: one GET drives everything below ---------------- */

async function pollOnce() {
  const { desired } = await getShadow();
  const isFirstPoll = prevDesired === null;

  if (!isFirstPoll) logDesiredChanges(prevDesired, desired);
  prevDesired = desired;

  // first poll = "boot / Wi-Fi reconnect" — mirrors the real resync in the
  // design doc's bridge mapping: re-confirm every armed slot, EXCEPT a
  // one-shot (days=0) whose time has already passed today. Re-arming that one
  // would either (a) make an alarm that already rang+disarmed fire again
  // tomorrow, since days=0 matches every day, or (b) fire a day late for one
  // that was set while this "device" was never running to receive it at all.
  // Either way: don't send the equivalent of $ALM, just correct desired instead.
  if (isFirstPoll) {
    console.log('[resync] boot/reconnect — checking all armed slots');
    lastTestRing = desired.test_ring;
    lastTestCancel = desired.test_cancel;
    const nowSec = nowSecondsSinceMidnight();
    for (const [slot, a] of Object.entries(desired.alarms || {})) {
      if (!a.exists) continue;
      if (a.armed && a.days === 0 && timeStringToSeconds(a.time) <= nowSec) {
        await patchDesired({ alarms: { [slot]: { armed: false } } });
        const settled = await waitUntilDesiredArmedIs(slot, false);
        if (!settled) console.log(`[resync] slot ${slot} correction still not visible after 8s — continuing anyway`);
        await patchReported({ alarms: { [slot]: { time: a.time, days: a.days, wave_target: a.wave_target, armed: false } } });
        lastEchoed[slot] = JSON.stringify({ time: a.time, days: a.days, wave_target: a.wave_target, armed: false });
        console.log(`[resync] slot ${slot} one-shot already passed — correcting armed=false instead of re-arming`);
      } else {
        await patchReported({ alarms: { [slot]: { time: a.time, days: a.days, wave_target: a.wave_target, armed: a.armed } } });
        lastEchoed[slot] = JSON.stringify({ time: a.time, days: a.days, wave_target: a.wave_target, armed: a.armed });
        console.log(`[resync] slot ${slot} confirmed armed=${a.armed}`);
      }
    }
  }

  // heartbeat, throttled to every 5s — matches the real $STA cadence, and
  // deliberately not every poll given how fast that burns NETPIE's free quota
  if (Date.now() - lastHeartbeatAt >= 5000) {
    lastHeartbeatAt = Date.now();
    const armedCount = Object.values(desired.alarms || {}).filter((a) => a.exists && a.armed).length;
    if (!ringing) {
      const state = armedCount > 0 ? 'ARMED' : 'IDLE';
      await patchReported({ state, ring_slot: -1, rtc_time: nowHms(), last_seen: Math.floor(Date.now() / 1000) });
      console.log(`[heartbeat] state=${state}`);
    } else {
      await patchReported({ rtc_time: nowHms(), last_seen: Math.floor(Date.now() / 1000) });
    }
  }

  // echo alarm changes back into reported, like a real ACK round-trip
  if (!isFirstPoll) for (const [slot, a] of Object.entries(desired.alarms || {})) {
    if (!a.exists) continue;
    const key = JSON.stringify({ time: a.time, days: a.days, wave_target: a.wave_target, armed: a.armed });
    if (lastEchoed[slot] === key) continue;
    lastEchoed[slot] = key;
    setTimeout(() => {
      patchReported({ alarms: { [slot]: { time: a.time, days: a.days, wave_target: a.wave_target, armed: a.armed } } })
        .then(() => console.log(`[echo] slot ${slot} confirmed`))
        .catch(console.error);
    }, 1500);
  }

  // test ring start/cancel — ignored on the first poll, see above
  if (!isFirstPoll && desired.test_ring !== undefined && desired.test_ring !== lastTestRing) {
    lastTestRing = desired.test_ring;
    if (!ringing) startRinging('test', null, desired.test_waves || 5).catch(console.error);
  }
  if (!isFirstPoll && desired.test_cancel !== undefined && desired.test_cancel !== lastTestCancel) {
    lastTestCancel = desired.test_cancel;
    if (ringing && ringing.kind === 'test') { ringing = null; patchReported({ state: 'ARMED', ring_slot: -1, wave_count: 0 }).catch(console.error); console.log('[test ring] cancelled\n'); }
  }

  // real scheduled alarms — checked to the minute, same slot can't re-fire within the same minute.
  // Skipped on the first poll: that's the resync above, which already decided
  // per-slot whether to arm/correct each one. This block still reads the
  // snapshot from the TOP of this function (pre-correction), so running it on
  // the same poll could re-fire a one-shot resync just disarmed for being overdue.
  if (!isFirstPoll) {
    const now = new Date();
    const hhmm = `${pad2(now.getHours())}:${pad2(now.getMinutes())}`;
    for (const [slot, a] of Object.entries(desired.alarms || {})) {
      if (!a.exists || !a.armed) continue;
      if (a.time.slice(0, 5) !== hhmm || !dayMatches(a.days, now)) continue;
      const key = `${slot}:${hhmm}`;
      if (firedThisMinute.has(key)) continue;
      firedThisMinute.add(key);
      if (ringing) { skipDueAlarm(slot).catch(console.error); continue; }
      startRinging('alarm', Number(slot), a.wave_target).catch(console.error);
    }
    if (firedThisMinute.size > 200) firedThisMinute.clear();
  }
}

/* ---------------- interactive wave input ---------------- */

const rl = readline.createInterface({ input: process.stdin });
rl.on('line', () => {
  if (!ringing) { console.log('(nothing is ringing right now)'); return; }
  ringing.waveCount++;
  patchReported({ wave_count: ringing.waveCount }).catch(console.error);
  console.log(`wave ${ringing.waveCount}/${ringing.waveTarget}`);
  if (ringing.waveCount >= ringing.waveTarget) dismissRinging().catch(console.error);
});

console.log(`ESP32 simulator running on device ${NETPIE_CLIENT_ID} — Ctrl+C to stop`);
console.log('Press Enter at any time to simulate one hand wave while something is ringing.\n');

// self-scheduling, not setInterval — a poll (esp. the first-poll resync, which
// can do several awaited NETPIE round-trips) can take longer than 2s, and an
// overlapping second poll would read desired before the first one's writes
// land, re-echoing stale values right back over a correction that just happened
async function loop() {
  try { await pollOnce(); } catch (e) { console.error(e); }
  setTimeout(loop, 2000);
}
loop();
