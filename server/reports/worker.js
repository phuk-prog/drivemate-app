// Reports shared between drivers: the server, for Cloudflare Workers with a D1 database. How to set it up: README.md.
//
//   POST /v1/reports   {kind, road, lat, lon, heading?}   one driver's report
//   GET  /v1/reports?cells=257_-11,257_-10                what is reported in these squares of 0.2 degrees
//
// Kept: what, where, which way, when, and a mark that says two reports came from the same place on the internet. The mark
// is made anew every day from a secret and cannot be turned back into an address. Everything goes when the report is over.

// How long each is likely to last, in hours: the same as in the app (SharedHazards.Kind).
const HOURS = {
  Flood: 24, Object: 3, Crash: 3, Closed: 24, Ice: 8, Pothole: 720, Traffic: 1, Police: 1, Weather: 3, Lane: 6, MobileCamera: 2,
};
const CELL = 0.2;
const MOST_AN_HOUR = 20; // from one place
const SAME_M = 200;      // as near as this, and going the same way, it is the same thing

const json = (body, status = 200) =>
  new Response(JSON.stringify(body), { status, headers: { "content-type": "application/json", "cache-control": "no-store" } });
const cellOf = (lat, lon) => `${Math.floor(lat / CELL)}_${Math.floor(lon / CELL)}`;

function metres(a, b) {
  const y = (a.lat - b.lat) * 111195, x = (a.lon - b.lon) * 111195 * Math.cos((a.lat * Math.PI) / 180);
  return Math.hypot(x, y);
}

function sameWay(a, b) {
  if (a === null || b === null) return true;
  return Math.abs(((a - b + 540) % 360) - 180) < 60;
}

async function markOf(request, env, now) {
  const from = request.headers.get("cf-connecting-ip") || "";
  const text = `${env.SECRET}|${Math.floor(now / 86400000)}|${from}`;
  const hash = new Uint8Array(await crypto.subtle.digest("SHA-256", new TextEncoder().encode(text)));
  return [...hash.slice(0, 12)].map((b) => b.toString(16).padStart(2, "0")).join("");
}

// The report as it is to be kept, or null when it does not fit.
function read(o) {
  if (typeof o !== "object" || o === null || !Object.hasOwn(HOURS, o.kind)) return null;
  const { lat, lon } = o;
  if (typeof lat !== "number" || typeof lon !== "number" || !(lat >= 49 && lat <= 61.5 && lon >= -9 && lon <= 2.5)) return null;
  const heading = typeof o.heading === "number" && o.heading >= 0 && o.heading <= 360 ? Math.round(o.heading) % 360 : null;
  const road = typeof o.road === "string" ? o.road.replace(/[^\p{L}\p{N} '()\/-]/gu, "").slice(0, 40) : "";
  return { kind: o.kind, road, lat, lon, heading };
}

async function add(request, env, now) {
  if (Number(request.headers.get("content-length") || 0) > 2000) return json({ error: "too long" }, 413);
  const text = await request.text();
  if (text.length > 2000) return json({ error: "too long" }, 413);
  let r = null;
  try {
    r = read(JSON.parse(text));
  } catch {
    // not JSON
  }
  if (!r) return json({ error: "not a report" }, 400);
  const mark = await markOf(request, env, now);
  const { n } = await env.DB.prepare("SELECT COUNT(*) AS n FROM reports WHERE mark = ? AND seen > ?").bind(mark, now - 3600000).first();
  if (n >= MOST_AN_HOUR) return json({ error: "too many" }, 429);
  await env.DB.prepare("INSERT INTO reports (kind, road, lat, lon, heading, cell, seen, until, mark) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?)")
    .bind(r.kind, r.road, r.lat, r.lon, r.heading, cellOf(r.lat, r.lon), now, now + HOURS[r.kind] * 3600000, mark).run();
  return json({ ok: true }, 201);
}

async function list(url, env, now) {
  const cells = (url.searchParams.get("cells") || "").split(",").filter((c) => /^-?\d{1,4}_-?\d{1,4}$/.test(c)).slice(0, 9);
  if (!cells.length) return json({ error: "no squares" }, 400);
  const { results } = await env.DB.prepare(
    `SELECT kind, road, lat, lon, heading, seen, mark FROM reports WHERE cell IN (${cells.map(() => "?").join(",")}) AND until > ? ORDER BY seen DESC LIMIT 2000`,
  ).bind(...cells, now).all();
  // Several drivers about one thing: told once, by the newest, with how many they are.
  const out = [];
  for (const r of results) {
    const known = out.find((o) => o.kind === r.kind && metres(o, r) < SAME_M && sameWay(o.heading, r.heading));
    if (known) known.marks.add(r.mark);
    else if (out.length < 500) out.push({ ...r, marks: new Set([r.mark]) });
  }
  return json({ reports: out.map(({ mark, marks, ...r }) => ({ ...r, drivers: marks.size })) });
}

export default {
  async fetch(request, env) {
    const url = new URL(request.url), now = Date.now();
    // Without the secret the marks could be turned back into addresses: better no server at all.
    if (!env.SECRET) return json({ error: "SECRET is not set" }, 503);
    if (url.pathname !== "/v1/reports") return json({ error: "nothing here" }, 404);
    if (request.method === "POST") return add(request, env, now);
    if (request.method === "GET") return list(url, env, now);
    return json({ error: "not that way" }, 405);
  },
  // Every hour: what is over goes for good.
  async scheduled(_event, env) {
    await env.DB.prepare("DELETE FROM reports WHERE until <= ?").bind(Date.now()).run();
  },
};
