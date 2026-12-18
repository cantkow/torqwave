// Cloudflare Worker for torqwave.c21r.com
// Serves chunked release downloads (with HTTP Range/HEAD), Git mirror aliases
// redirecting to static CDN-served bare repos (/torqwave.git and /torqwave.wiki.git),
// wiki routes, and GitHub-compatible /blob/, /tree/, /raw/, /cantkow/torqwave/, and legacy /BobClawblaw/torqwave/ paths.

let cachedMeta = null;

async function loadMeta(env, origin) {
  if (cachedMeta) return cachedMeta;
  try {
    const resp = await env.ASSETS.fetch(new Request(`${origin}/data/mirror-meta.json`));
    if (resp.ok) {
      cachedMeta = await resp.json();
      return cachedMeta;
    }
  } catch (_) {}
  return {
    latest_tag: "v0.28.1",
    git_repos: { torqwave: "torqwave", "torqwave.wiki": "torqwave.wiki" },
    releases_assets: {},
    wiki_pages: {},
    docs_html: {},
    root_docs_html: {},
  };
}

function fetchAsset(env, origin, assetPath, init) {
  return env.ASSETS.fetch(new Request(`${origin}${assetPath}`, init));
}

function parseByteRange(rangeHeader, totalSize) {
  if (!rangeHeader || !rangeHeader.startsWith("bytes=")) return null;
  const spec = rangeHeader.slice("bytes=".length).split(",")[0].trim();
  const dash = spec.indexOf("-");
  if (dash === -1) return { invalid: true };
  const startStr = spec.slice(0, dash).trim();
  const endStr = spec.slice(dash + 1).trim();

  let start;
  let end;
  if (startStr === "") {
    const suffix = Number(endStr);
    if (!Number.isFinite(suffix) || suffix <= 0) return { invalid: true };
    start = Math.max(0, totalSize - suffix);
    end = totalSize - 1;
  } else {
    start = Number(startStr);
    end = endStr === "" ? totalSize - 1 : Number(endStr);
    if (!Number.isFinite(start) || !Number.isFinite(end) || start < 0 || start > end || start >= totalSize) {
      return { invalid: true };
    }
    end = Math.min(end, totalSize - 1);
  }
  return { start, end };
}

async function handleReleaseDownload(request, env, ctx, origin, meta, tag, filename) {
  if (request.method !== "GET" && request.method !== "HEAD") {
    return new Response("Method not allowed\n", {
      status: 405,
      headers: { "content-type": "text/plain; charset=utf-8" },
    });
  }

  const key = `${tag}/${filename}`;
  const entry = (meta.releases_assets || {})[key];
  if (!entry) {
    return new Response("Release asset not found\n", {
      status: 404,
      headers: { "content-type": "text/plain; charset=utf-8" },
    });
  }

  if (entry.kind === "direct") {
    const resp = await fetchAsset(env, origin, entry.asset_path, { method: request.method });
    if (!resp.ok) {
      return new Response("Release asset missing\n", {
        status: 404,
        headers: { "content-type": "text/plain; charset=utf-8" },
      });
    }
    const headers = new Headers(resp.headers);
    if (entry.content_type) headers.set("content-type", entry.content_type);
    if (entry.sha256) headers.set("x-content-sha256", entry.sha256);
    headers.set("cache-control", "public, max-age=86400");
    if (entry.attachment) {
      headers.set("content-disposition", `attachment; filename="${filename}"`);
    }
    return new Response(request.method === "HEAD" ? null : resp.body, {
      status: resp.status,
      headers,
    });
  }

  // Chunked binary release download (supports HEAD, full GET, and HTTP 206 byte ranges)
  const mResp = await fetchAsset(env, origin, entry.manifest_path);
  if (!mResp.ok) {
    return new Response("Release manifest missing\n", {
      status: 404,
      headers: { "content-type": "text/plain; charset=utf-8" },
    });
  }
  const manifest = await mResp.json();
  const totalSize = Number(manifest.size || 0);
  const chunks = Array.isArray(manifest.chunks) ? manifest.chunks : [];
  const basePath = manifest.base_path || entry.manifest_path.replace(/\/manifest\.json$/, "");

  const headers = new Headers({
    "content-type": manifest.content_type || "application/octet-stream",
    "content-disposition": `attachment; filename="${manifest.filename || filename}"`,
    "accept-ranges": "bytes",
    "cache-control": "public, max-age=86400",
  });
  if (manifest.sha256) {
    headers.set("etag", `"sha256-${manifest.sha256}"`);
    headers.set("x-content-sha256", manifest.sha256);
  }

  const rangeHeader = request.headers.get("range");
  let start = 0;
  let end = totalSize - 1;
  let status = 200;

  if (rangeHeader) {
    const parsed = parseByteRange(rangeHeader, totalSize);
    if (parsed && parsed.invalid) {
      return new Response("Range Not Satisfiable\n", {
        status: 416,
        headers: { "content-range": `bytes */${totalSize}` },
      });
    }
    if (parsed) {
      start = parsed.start;
      end = parsed.end;
      status = 206;
      headers.set("content-range", `bytes ${start}-${end}/${totalSize}`);
    }
  }

  const outLength = Math.max(0, end - start + 1);
  headers.set("content-length", String(outLength));

  if (request.method === "HEAD" || outLength === 0) {
    return new Response(null, { status, headers });
  }

  const plan = [];
  let offset = 0;
  for (const ch of chunks) {
    const chSize = Number(ch.size || 0);
    const chStart = offset;
    const chEnd = offset + chSize - 1;
    offset += chSize;
    if (chEnd < start || chStart > end) continue;
    plan.push({
      name: ch.name,
      chSize,
      localStart: Math.max(0, start - chStart),
      localEnd: Math.min(chSize - 1, end - chStart),
    });
  }

  const { readable, writable } = new TransformStream();
  const pump = (async () => {
    try {
      for (const item of plan) {
        const isFullChunk = item.localStart === 0 && item.localEnd === item.chSize - 1;
        const assetUrl = `${basePath}/${item.name}`;
        if (isFullChunk) {
          const cResp = await fetchAsset(env, origin, assetUrl);
          if (!cResp.ok || !cResp.body) {
            throw new Error(`Missing release chunk ${assetUrl}: HTTP ${cResp.status}`);
          }
          await cResp.body.pipeTo(writable, { preventClose: true });
        } else {
          const cResp = await fetchAsset(env, origin, assetUrl, {
            headers: { range: `bytes=${item.localStart}-${item.localEnd}` },
          });
          if (!cResp.ok) {
            throw new Error(`Missing release chunk ${assetUrl}: HTTP ${cResp.status}`);
          }
          if (cResp.status === 206 && cResp.body) {
            await cResp.body.pipeTo(writable, { preventClose: true });
          } else {
            const fullBuf = await cResp.arrayBuffer();
            const sliced = new Uint8Array(fullBuf, item.localStart, item.localEnd - item.localStart + 1);
            const writer = writable.getWriter();
            await writer.write(sliced);
            writer.releaseLock();
          }
        }
      }
      await writable.close();
    } catch (err) {
      try {
        await writable.abort(err);
      } catch (_) {}
    }
  })();

  ctx.waitUntil(pump);
  return new Response(readable, { status, headers });
}

export default {
  async fetch(request, env, ctx) {
    const url = new URL(request.url);
    let pathname = url.pathname;
    const meta = await loadMeta(env, url.origin);
    const gitRepos = meta.git_repos || { torqwave: "torqwave", "torqwave.wiki": "torqwave.wiki" };

    // Block direct external access to internal release chunks
    if (pathname.startsWith("/_chunks/")) {
      return new Response("Not found\n", {
        status: 404,
        headers: { "content-type": "text/plain; charset=utf-8" },
      });
    }

    // 1. Git alias redirects to CDN-served Dumb HTTP bare repos (/<repo>.git/...)
    const gitAlias = pathname.match(/^\/git\/([^/]+?)(?:\.git)?(\/.*)?$/i);
    if (gitAlias) {
      const canon = gitRepos[decodeURIComponent(gitAlias[1]).toLowerCase()];
      if (!canon) {
        return new Response("Repository not found\n", {
          status: 404,
          headers: { "content-type": "text/plain; charset=utf-8" },
        });
      }
      const rest = gitAlias[2] || "/";
      return Response.redirect(`${url.origin}/${canon}.git${rest}${url.search}`, 302);
    }

    // /torqwave/(info/refs|HEAD|objects/...) without .git suffix
    const shortGit = pathname.match(/^\/torqwave\/(info\/refs|HEAD|objects\/.*)$/);
    if (shortGit) {
      return Response.redirect(`${url.origin}/torqwave.git/${shortGit[1]}${url.search}`, 302);
    }

    // /(cantkow|BobClawblaw)/torqwave.wiki(.git)/... -> /torqwave.wiki.git/...
    const ownerWikiGit = pathname.match(/^\/(?:cantkow|bobclawblaw)\/torqwave\.wiki(?:\.git)?(\/.*)?$/i);
    if (ownerWikiGit) {
      const rest = ownerWikiGit[1] || "/";
      return Response.redirect(`${url.origin}/torqwave.wiki.git${rest}${url.search}`, 302);
    }

    // /(cantkow|BobClawblaw)/torqwave.git/... -> /torqwave.git/...
    const ownerMainGit = pathname.match(/^\/(?:cantkow|bobclawblaw)\/torqwave\.git(\/.*)?$/i);
    if (ownerMainGit) {
      const rest = ownerMainGit[1] || "/";
      return Response.redirect(`${url.origin}/torqwave.git${rest}${url.search}`, 302);
    }

    // 2. Strip GitHub-style /(cantkow|BobClawblaw)/torqwave prefix so swapped URLs work seamlessly
    const ownerPrefix = pathname.match(/^\/(?:cantkow|bobclawblaw)\/torqwave(\/.*)?$/i);
    if (ownerPrefix) {
      const rest = ownerPrefix[1] || "/";
      if (rest === "/") {
        return Response.redirect(`${url.origin}/source/`, 302);
      }
      if (/^\/(info\/refs|HEAD|objects\/)/.test(rest)) {
        return Response.redirect(`${url.origin}/torqwave.git${rest}${url.search}`, 302);
      }
      pathname = rest;
    }

    // 3. Release latest + downloads shortcuts
    const latestTag = meta.latest_tag || "v0.28.1";
    if (pathname === "/downloads" || pathname === "/downloads/" || pathname === "/releases/latest" || pathname === "/releases/latest/") {
      return Response.redirect(`${url.origin}/releases/tag/${encodeURIComponent(latestTag)}/`, 302);
    }

    const latestDl = pathname.match(/^\/releases\/latest\/download\/(.+)$/);
    if (latestDl) {
      const fname = decodeURIComponent(latestDl[1]);
      return handleReleaseDownload(request, env, ctx, url.origin, meta, latestTag, fname);
    }

    const tagDl = pathname.match(/^\/releases\/download\/([^/]+)\/(.+)$/);
    if (tagDl) {
      const tag = decodeURIComponent(tagDl[1]);
      const fname = decodeURIComponent(tagDl[2]);
      return handleReleaseDownload(request, env, ctx, url.origin, meta, tag, fname);
    }

    // 4. Raw file routes (/raw/<ref>/<path>)
    const rawMatch = pathname.match(/^\/raw\/[^/]+\/(.+)$/);
    if (rawMatch) {
      const relPath = rawMatch[1].replace(/^\/+/, "");
      if (relPath.startsWith("docs/")) {
        const docsSub = relPath.slice("docs/".length);
        return fetchAsset(env, url.origin, `/${docsSub}`, { method: request.method });
      }
      return fetchAsset(env, url.origin, `/_raw/${relPath}`, { method: request.method });
    }

    // 5. GitHub-style /blob/<ref>/<path> and /tree/<ref>/<path> routes
    const blobMatch = pathname.match(/^\/blob\/[^/]+\/(.+)$/);
    if (blobMatch) {
      const relPath = decodeURIComponent(blobMatch[1]).replace(/^\/+/, "");
      const rootHtml = (meta.root_docs_html || {})[relPath];
      if (rootHtml) {
        return Response.redirect(`${url.origin}${rootHtml}${url.hash || ""}`, 302);
      }
      const docsHtml = (meta.docs_html || {})[relPath];
      if (docsHtml) {
        return Response.redirect(`${url.origin}${docsHtml}${url.hash || ""}`, 302);
      }
      return Response.redirect(`${url.origin}/source/?file=${encodeURIComponent(relPath)}`, 302);
    }

    const treeMatch = pathname.match(/^\/tree\/[^/]+(?:\/(.*))?$/);
    if (treeMatch) {
      const sub = decodeURIComponent(treeMatch[1] || "").replace(/^\/+|\/+$/g, "");
      if (!sub) {
        return Response.redirect(`${url.origin}/source/`, 302);
      }
      return Response.redirect(`${url.origin}/source/?dir=${encodeURIComponent(sub)}`, 302);
    }

    // 6. Wiki routes (/wiki, /wiki/<Page>)
    if (pathname === "/wiki") {
      return Response.redirect(`${url.origin}/wiki/`, 302);
    }
    if (pathname.startsWith("/wiki/")) {
      const direct = await fetchAsset(env, url.origin, pathname, { method: request.method });
      if (direct.status !== 404) return direct;
      const slug = decodeURIComponent(pathname.slice("/wiki/".length)).replace(/\/+$/, "").replace(/\.md$/i, "");
      const mapped = (meta.wiki_pages || {})[slug.toLowerCase()];
      if (mapped) {
        return Response.redirect(`${url.origin}${mapped}`, 302);
      }
    }

    // 7. Fall back to static assets
    const assetResp = await fetchAsset(env, url.origin, pathname, { method: request.method });
    if (assetResp.status !== 404) {
      return assetResp;
    }

    // Return an empty 0-byte 404 for missing .git/ loose objects so Git HTTP/2 clients never abort mid-body
    if (/\.git(\/|$)/i.test(pathname) || pathname.startsWith("/git/")) {
      return new Response(null, {
        status: 404,
        headers: { "cache-control": "no-store" },
      });
    }

    const notFound = await fetchAsset(env, url.origin, "/404.html");
    if (notFound.ok) {
      return new Response(await notFound.text(), {
        status: 404,
        headers: {
          "content-type": "text/html; charset=utf-8",
          "cache-control": "no-store",
        },
      });
    }
    return new Response("Not found\n", {
      status: 404,
      headers: { "content-type": "text/plain; charset=utf-8" },
    });
  },
};
