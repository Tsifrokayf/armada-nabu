/**
 * Optional Cloudflare Worker relay for zero-login 1-tap Armada Touch Controls
 * community layout uploads (forwards validated JSON layouts to GitHub Issues
 * with label "touch-layout" on Tsifrokayf/armada-nabu).
 *
 * Deploy:
 *   wrangler secret put GITHUB_TOKEN   # Fine-grained PAT with Issues: Read/Write
 *   wrangler deploy worker.js
 * Then paste your Worker URL in Touch Controls -> Share -> Community Server URL.
 */

const GITHUB_REPO = "Tsifrokayf/armada-nabu";

export default {
  async fetch(request, env) {
    const url = new URL(request.url);
    const cors = {
      "Access-Control-Allow-Origin": "*",
      "Access-Control-Allow-Methods": "GET, POST, OPTIONS",
      "Access-Control-Allow-Headers": "Content-Type",
      "Content-Type": "application/json",
    };
    if (request.method === "OPTIONS") return new Response(null, { status: 204, headers: cors });

    if (request.method === "GET" && url.pathname === "/layouts") {
      const gh = await fetch(
        `https://api.github.com/repos/${GITHUB_REPO}/issues?labels=touch-layout&state=open&per_page=100`,
        { headers: { "User-Agent": "Armada-Touch-Relay/1.0", Accept: "application/vnd.github+json" } }
      );
      return new Response(await gh.text(), { status: gh.status, headers: cors });
    }

    if (request.method === "POST" && url.pathname === "/layouts") {
      let body;
      try {
        body = await request.json();
      } catch {
        return new Response(JSON.stringify({ error: "Invalid JSON" }), { status: 400, headers: cors });
      }
      if (!body || !Array.isArray(body.controls) || body.controls.length === 0 || body.controls.length > 48) {
        return new Response(JSON.stringify({ error: "Invalid controls array (1..48)" }), { status: 400, headers: cors });
      }
      const title = String(body.title || "Community Layout").slice(0, 64);
      const gameName = String(body.game_name || "Universal").slice(0, 64);
      const appid = String(body.appid || "0").replace(/[^0-9]/g, "") || "0";
      const author = String(body.author || "Steam Player").slice(0, 40);
      const desc = String(body.description || "").slice(0, 180);

      const issueTitle = `[${gameName} (${appid})] ${title} — by ${author}`;
      const issueBody =
        `**Game:** ${gameName} (\`AppID: ${appid}\`)\n` +
        `**Author (Steam):** \`${author}\`\n` +
        `**Description:** ${desc}\n\n` +
        "```json\n" + JSON.stringify(body) + "\n```\n";

      const gh = await fetch(`https://api.github.com/repos/${GITHUB_REPO}/issues`, {
        method: "POST",
        headers: {
          Authorization: `Bearer ${env.GITHUB_TOKEN}`,
          "User-Agent": "Armada-Touch-Relay/1.0",
          Accept: "application/vnd.github+json",
          "Content-Type": "application/json",
        },
        body: JSON.stringify({ title: issueTitle, body: issueBody, labels: ["touch-layout"] }),
      });
      const out = await gh.json();
      return new Response(JSON.stringify({ ok: gh.ok, url: out.html_url || "", number: out.number }), {
        status: gh.ok ? 200 : gh.status,
        headers: cors,
      });
    }

    return new Response(JSON.stringify({ error: "Not found" }), { status: 404, headers: cors });
  },
};
