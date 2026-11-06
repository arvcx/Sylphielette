#!/usr/bin/env node
// Signs a Zephyr release manifest.
//
// Produces the envelope UpdateChecker verifies:
//   { "payload": "<base64 release JSON>", "signature": "<base64 RSASSA-PKCS1-SHA256>" }
//
// The private key NEVER enters this repository. It is read from a path given
// by --key or the ARVC_RELEASE_KEY environment variable; by default that is
// the license server's key (the same keypair the compiled
// keys::kManifestPublicKey verifies against), kept at
// ~/Desktop/luminous-license-server/secrets/license_private.pem.
//
// Usage:
//   node tools\sign-release-manifest.mjs --version 0.2.0 \
//        --notes https://example.invalid/notes/0.2.0 \
//        --asset windows=build-vs\x64\Release\Zephyr.exe \
//        [--published-at 1750000000] [--out release-manifest.json] \
//        [--key path\to\private.pem]
//
// --asset PLATFORM=FILE may repeat; the file's sha256 is computed and stored
// alongside the URL it will be published at (--asset-url PLATFORM=URL, also
// repeatable; defaults to the file name).
//
// Exit codes: 0 signed, 1 bad arguments, 2 missing key, 3 key rejected.

import { createHash, createSign } from "node:crypto";
import { readFileSync, writeFileSync } from "node:fs";
import { basename } from "node:path";

const args = process.argv.slice(2);
function argValue(name) {
  const i = args.indexOf(name);
  return i >= 0 && i + 1 < args.length ? args[i + 1] : undefined;
}

const version = argValue("--version");
if (!version) {
  console.error("usage: --version <semver> is required (see the header comment)");
  process.exit(1);
}

const keyPath = argValue("--key") ?? process.env.ARVC_RELEASE_KEY;
if (!keyPath) {
  console.error(
    "no private key: pass --key <pem> or set ARVC_RELEASE_KEY to the PEM path " +
      "(the key file itself stays outside the repository)",
  );
  process.exit(2);
}

let privateKey;
try {
  privateKey = readFileSync(keyPath, "utf8");
} catch (error) {
  console.error(`cannot read the private key at ${keyPath}: ${error.message}`);
  process.exit(2);
}

const assets = [];
const fileArgs = [];
for (let i = 0; i < args.length; ++i) {
  if (args[i] === "--asset" && i + 1 < args.length) fileArgs.push(args[++i]);
}
const urlArgs = [];
for (let i = 0; i < args.length; ++i) {
  if (args[i] === "--asset-url" && i + 1 < args.length) urlArgs.push(args[++i]);
}
const urls = new Map(urlArgs.map((entry) => [entry.slice(0, entry.indexOf("=")), entry.slice(entry.indexOf("=") + 1)]));

for (const entry of fileArgs) {
  const eq = entry.indexOf("=");
  if (eq <= 0) {
    console.error(`--asset expects PLATFORM=FILE, got: ${entry}`);
    process.exit(1);
  }
  const platform = entry.slice(0, eq);
  const file = entry.slice(eq + 1);
  let data;
  try {
    data = readFileSync(file);
  } catch (error) {
    console.error(`cannot read asset ${file}: ${error.message}`);
    process.exit(1);
  }
  const sha256 = createHash("sha256").update(data).digest("hex");
  assets.push({ platform, url: urls.get(platform) ?? basename(file), sha256 });
  console.log(`asset ${platform}: ${basename(file)} sha256 ${sha256}`);
}

const release = { version };
const notes = argValue("--notes");
if (notes) release.notes = notes;
const publishedAt = argValue("--published-at");
release.published_at = publishedAt ? Number(publishedAt) : Math.floor(Date.now() / 1000);
if (assets.length > 0) release.assets = assets;

// The signed bytes are exactly the release JSON as serialized here; the
// client base64-decodes "payload" and verifies those bytes, so no canonical
// JSON re-serialization is involved on the verifying side.
const payload = Buffer.from(JSON.stringify(release), "utf8");
const signature = createSign("sha256").update(payload).sign({
  key: privateKey,
  padding: 1 /* RSA_PKCS1_PADDING */,
});

const envelope = {
  payload: payload.toString("base64"),
  signature: signature.toString("base64"),
};

const out = argValue("--out") ?? "release-manifest.json";
writeFileSync(out, JSON.stringify(envelope, null, 2) + "\n");
console.log(`signed manifest written: ${out} (version ${version}, ${assets.length} asset(s))`);
console.log("serve this file as the updates.manifest_url endpoint");
