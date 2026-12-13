// Optimizer feedback relay (Cloudflare Worker).
// The app posts feedback, crash and freeze reports here in the same shape Discord takes;
// only this Worker knows the webhook (secret DISCORD_WEBHOOK), so nothing in the exe can
// be used to delete it. Each report is rebuilt from the fields the app sends, with pings
// turned off, and each IP gets a few reports a minute.
//
// Deploy: Cloudflare dashboard > Workers & Pages > Create > Worker, paste this file, Deploy.
// Then Settings > Variables and Secrets > add a Secret named DISCORD_WEBHOOK (the webhook URL).
// Optional, stronger limit: a rate limiting binding named LIMITER (see relay/README.md).

const MAX_BYTES = 9 * 1024 * 1024;   // Discord takes 10 MB per message without server boosts
const PER_MINUTE = 3;                 // reports per IP per minute when there's no LIMITER binding

// Fallback limiter: per Worker instance only, so it's loose, but it stops one PC looping.
const recent = new Map();
function overLimit(ip) {
  const now = Date.now();
  const hits = (recent.get(ip) || []).filter((t) => now - t < 60000);
  hits.push(now);
  recent.set(ip, hits);
  if (recent.size > 5000) recent.clear();
  return hits.length > PER_MINUTE;
}

// Only what the app sends, with every mention (@everyone, roles, users) switched off.
function clean(p) {
  return {
    username: String(p.username || "Optimizer").slice(0, 80),
    content: String(p.content || "").slice(0, 300),
    embeds: Array.isArray(p.embeds) ? p.embeds.slice(0, 1) : [],
    allowed_mentions: { parse: [] },
  };
}

export default {
  async fetch(req, env) {
    const nope = (status) => new Response(null, { status });
    // the app identifies itself; anything else (scanners, browsers) gets a plain 404
    if (req.method !== "POST" || !(req.headers.get("User-Agent") || "").startsWith("Optimizer") || !req.headers.get("X-Optimizer"))
      return nope(404);
    const len = Number(req.headers.get("Content-Length") || 0);
    if (!len || len > MAX_BYTES) return nope(413);
    const ip = req.headers.get("CF-Connecting-IP") || "unknown";
    const limited = env.LIMITER ? !(await env.LIMITER.limit({ key: ip })).success : overLimit(ip);
    if (limited) return nope(429);
    if (!env.DISCORD_WEBHOOK) return nope(503);

    const type = req.headers.get("Content-Type") || "";
    let init;
    try {
      if (type.startsWith("application/json")) {
        init = { headers: { "Content-Type": "application/json" }, body: JSON.stringify(clean(await req.json())) };
      } else if (type.startsWith("multipart/form-data")) {
        // crash / freeze reports: the payload plus up to 3 attached files
        const form = await req.formData();
        const out = new FormData();
        let files = 0;
        for (const [key, value] of form) {
          if (key === "payload_json" && typeof value === "string") out.append(key, JSON.stringify(clean(JSON.parse(value))));
          else if (/^files\[\d\]$/.test(key) && typeof value !== "string" && files < 3) out.append(`files[${files++}]`, value, value.name);
        }
        if (!out.has("payload_json")) return nope(400);
        init = { body: out };
      } else return nope(415);
    } catch {
      return nope(400);
    }

    const r = await fetch(env.DISCORD_WEBHOOK, { method: "POST", ...init });
    return nope(r.ok ? 204 : 502);
  },
};
