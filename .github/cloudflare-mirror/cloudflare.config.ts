import { bindings, defineConfig } from "cf/config";
import * as entrypoint from "./worker.js" with { type: "cf-worker" };

const accountId = process.env.CLOUDFLARE_ACCOUNT_ID;
if (!accountId) {
  throw new Error("CLOUDFLARE_ACCOUNT_ID environment variable is required");
}

export default defineConfig({
  accountId,
  worker: {
    name: "torqwave-c21r",
    compatibilityDate: "2026-12-11",
    entrypoint,
    workersDev: true,
    domains: ["torqwave.c21r.com"],
    assets: {
      htmlHandling: "auto-trailing-slash",
      notFoundHandling: "none",
      runWorkerFirst: [
        "/git/*",
        "/torqwave/info/refs",
        "/torqwave/HEAD",
        "/torqwave/objects/*",
        "/cantkow/*",
        "/Cantkow/*",
        "/BobClawblaw/*",
        "/bobclawblaw/*",
        "/releases/latest",
        "/releases/latest/*",
        "/releases/download/*",
        "/downloads",
        "/downloads/*",
        "/blob/*",
        "/tree/*",
        "/raw/*",
        "/wiki",
        "/wiki/*",
        "/_chunks/*",
      ],
    },
    env: {
      ASSETS: bindings.assets(),
    },
    observability: {
      enabled: true,
      traces: {
        enabled: true,
      },
    },
  },
});
