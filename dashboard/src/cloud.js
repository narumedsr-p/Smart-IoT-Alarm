/* Talks to the local proxy (server/server.js), never to NETPIE directly —
   the proxy holds the device Token so it never reaches browser JS. */

const Cloud = {
  async getShadow() {
    const res = await fetch("/api/shadow");
    if (!res.ok) throw new Error(`getShadow failed: ${res.status}`);
    return res.json(); // { desired, reported }
  },

  async patchDesired(desiredPartial) {
    const res = await fetch("/api/shadow", {
      method: "PUT",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ desired: desiredPartial }),
    });
    if (!res.ok) throw new Error(`patchDesired failed: ${res.status}`);
    return res.json();
  },

  /* Polls /api/shadow every intervalMs and calls onUpdate(shadow) with the result.
     Returns a stop() function to cancel the polling. */
  startPolling(onUpdate, intervalMs = 2000) {
    let stopped = false;

    const pollOnce = async () => {
      if (stopped) return;
      try {
        const shadow = await Cloud.getShadow();
        onUpdate(shadow);
      } catch (error) {
        console.error("Cloud poll failed:", error);
      }
    };

    pollOnce();
    const intervalId = setInterval(pollOnce, intervalMs);

    return function stop() {
      stopped = true;
      clearInterval(intervalId);
    };
  },

  /* ---- one function per web UI action that should write to `desired` ---- */

  // "Save and send to clock" button — writes the whole alarm slot.
  // `alarm` uses the same shape app.js already keeps in its local `alarms` array.
  // `exists: true` is dashboard-only bookkeeping (see deleteAlarm) — the
  // device ignores it, it's not part of the UART frame.
  saveAlarm(alarm) {
    return Cloud.patchDesired({
      alarms: {
        [alarm.slot]: {
          time: alarm.time,
          days: alarm.days,
          wave_target: alarm.waveTarget,
          armed: alarm.armed,
          label: alarm.label || "",
          exists: true,
        },
      },
    });
  },

  // Armed toggle switch on an alarm card.
  setArmed(slot, armed) {
    return Cloud.patchDesired({ alarms: { [slot]: { armed } } });
  },

  // Delete button. The device has no "remove slot" command, only disarm
  // ($CAN), so armed:false is what actually stops the alarm. `exists:false`
  // rides along on top of that purely so the dashboard can tell "deleted"
  // apart from "toggled off" after a reload — the device ignores it.
  deleteAlarm(slot) {
    return Cloud.patchDesired({ alarms: { [slot]: { armed: false, exists: false } } });
  },

  // "Ring now" test button. The device watches test_ring for a change, so the
  // caller must pass the nonce it last saw (from the latest shadow) + 1.
  ringTestNow(nextTestRingNonce, waveTarget) {
    return Cloud.patchDesired({
      test_ring: nextTestRingNonce,
      test_waves: waveTarget,
    });
  },

  // "Stop music" while a test ring is going. A test ring has no real slot
  // (ring_slot -2), so armed:false can't cancel it — only $CAN,T can, same
  // nonce pattern as test_ring.
  cancelTestRing(nextTestCancelNonce) {
    return Cloud.patchDesired({ test_cancel: nextTestCancelNonce });
  },
};
