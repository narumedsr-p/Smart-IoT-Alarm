#!/usr/bin/env node
/* Minimal NETPIE shadow proxy — keeps the device Token out of browser JS.
   Zero npm dependencies (Node 22 has fetch built in). Also serves ../dashboard. */
"use strict";
const http = require("http");
const fs = require("fs");
const path = require("path");

function loadEnv(file) {
  if (!fs.existsSync(file)) return;
  for (const line of fs.readFileSync(file, "utf8").split("\n")) {
    const trimmed = line.trim();
    if (!trimmed || trimmed.startsWith("#")) continue;
    const eq = trimmed.indexOf("=");
    if (eq === -1) continue;
    const key = trimmed.slice(0, eq).trim();
    if (!(key in process.env)) process.env[key] = trimmed.slice(eq + 1).trim();
  }
}

/* dashboard may only ever patch `desired` — `reported` is device-owned (doc §2.1) */
function validateDesiredPatch(body) {
  if (!body || typeof body !== "object" || Array.isArray(body))
    throw new Error("body must be a JSON object");
  const keys = Object.keys(body);
  if (keys.length !== 1 || keys[0] !== "desired")
    throw new Error(
      'body must be {"desired": {...}} only — reported is device-owned',
    );
  if (
    typeof body.desired !== "object" ||
    body.desired === null ||
    Array.isArray(body.desired)
  )
    throw new Error('"desired" must be an object');
  return body.desired;
}

const NETPIE_SHADOW_URL = "https://api.netpie.io/v2/device/shadow/data";

async function getShadow(auth) {
  const res = await fetch(NETPIE_SHADOW_URL, {
    headers: { Authorization: auth },
  });
  if (!res.ok) throw new Error(`NETPIE GET shadow failed: ${res.status}`);
  const data = (await res.json()).data || {};
  return { desired: data.desired || {}, reported: data.reported || {} };
}

async function patchDesired(auth, desiredPartial) {
  const res = await fetch(NETPIE_SHADOW_URL, {
    method: "PUT", // merge write, not overwrite — see doc §2.1 "partial patch" model
    headers: { Authorization: auth, "Content-Type": "application/json" },
    body: JSON.stringify({ data: { desired: desiredPartial } }),
  });
  if (!res.ok) throw new Error(`NETPIE PUT shadow failed: ${res.status}`);
  return res.json();
}

const MIME = {
  ".html": "text/html",
  ".js": "text/javascript",
  ".css": "text/css",
  ".svg": "image/svg+xml",
};

function serveStatic(dashboardDir, req, res) {
  const reqPath = decodeURIComponent(req.url.split("?")[0]);
  const filePath = path.join(
    dashboardDir,
    reqPath === "/" ? "index.html" : reqPath,
  );
  if (!filePath.startsWith(dashboardDir)) {
    res.writeHead(403);
    return res.end();
  }
  fs.readFile(filePath, (err, content) => {
    if (err) {
      res.writeHead(404);
      return res.end("Not found");
    }
    res.writeHead(200, {
      "Content-Type":
        MIME[path.extname(filePath)] || "application/octet-stream",
      // dashboard is tiny static files edited often; never let the browser
      // serve a stale app.js/cloud.js after a code change
      "Cache-Control": "no-cache",
    });
    res.end(content);
  });
}

function readBody(req) {
  return new Promise((resolve, reject) => {
    let chunks = "";
    req.on("data", (c) => {
      chunks += c;
      if (chunks.length > 1e6) req.destroy();
    });
    req.on("end", () => {
      try {
        resolve(chunks ? JSON.parse(chunks) : {});
      } catch (e) {
        reject(e);
      }
    });
    req.on("error", reject);
  });
}

function createServer({ auth, dashboardDir }) {
  return http.createServer(async (req, res) => {
    try {
      if (req.url.startsWith("/api/shadow") && req.method === "GET") {
        const shadow = await getShadow(auth);
        res.writeHead(200, { "Content-Type": "application/json" });
        return res.end(JSON.stringify(shadow));
      }
      if (req.url.startsWith("/api/shadow") && req.method === "PUT") {
        const desired = validateDesiredPatch(await readBody(req));
        const result = await patchDesired(auth, desired);
        res.writeHead(200, { "Content-Type": "application/json" });
        return res.end(JSON.stringify(result));
      }
      if (req.method === "GET") return serveStatic(dashboardDir, req, res);
      res.writeHead(404);
      res.end("Not found");
    } catch (e) {
      res.writeHead(400, { "Content-Type": "application/json" });
      res.end(JSON.stringify({ error: e.message }));
    }
  });
}

if (require.main === module) {
  loadEnv(path.join(__dirname, ".env"));
  const { NETPIE_CLIENT_ID, NETPIE_TOKEN, PORT = "8787" } = process.env;
  if (!NETPIE_CLIENT_ID || !NETPIE_TOKEN) {
    console.error(
      "Missing NETPIE_CLIENT_ID / NETPIE_TOKEN — copy server/.env.example to server/.env and fill them in.",
    );
    process.exit(1);
  }
  const server = createServer({
    auth: `Device ${NETPIE_CLIENT_ID}:${NETPIE_TOKEN}`,
    dashboardDir: path.join(__dirname, "..", "dashboard"),
  });
  server.listen(PORT, () =>
    console.log(
      `Smart Alarm dashboard + NETPIE proxy on http://localhost:${PORT}`,
    ),
  );
}

module.exports = {
  validateDesiredPatch,
  createServer,
  getShadow,
  patchDesired,
};
