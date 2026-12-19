// SPDX-License-Identifier: GPL-3.0-or-later
// Stage D: GitHub access through `gh api` only (one token: gh keyring / github-pat),
// <= 1 request/s, ETag revalidation, backoff on 403/429/5xx.

import { execFile } from 'node:child_process';
import { promisify } from 'node:util';

const run = promisify(execFile);
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

export function parseInclude(out) {
  // `gh api -i` prints the status line + headers, a blank line, then the body.
  const idx = out.search(/\r?\n\r?\n/);
  const head = idx < 0 ? out : out.slice(0, idx);
  const body = idx < 0 ? '' : out.slice(idx).replace(/^\r?\n\r?\n/, '');
  const lines = head.split(/\r?\n/);
  const status = Number((lines[0].match(/\s(\d{3})\b/) || [])[1] || 0);
  const headers = {};
  for (const l of lines.slice(1)) {
    const i = l.indexOf(':');
    if (i > 0) headers[l.slice(0, i).trim().toLowerCase()] = l.slice(i + 1).trim();
  }
  return { status, headers, body };
}

export class GhClient {
  constructor({ cache, minIntervalMs = 1000, maxRetries = 4, exec = run, log = () => {} } = {}) {
    this.cache = cache; this.minIntervalMs = minIntervalMs; this.maxRetries = maxRetries;
    this.exec = exec; this.log = log; this.last = 0; this.requests = 0;
  }

  async throttle() {
    const wait = this.last + this.minIntervalMs - Date.now();
    if (wait > 0) await sleep(wait);
    this.last = Date.now();
  }

  /** GET an API path; returns parsed JSON (or text when raw) or null on 404. */
  async get(path, { raw = false } = {}) {
    const key = `gh:${raw ? 'raw:' : ''}${path}`;
    const cached = this.cache?.get(key);
    for (let attempt = 0; ; attempt++) {
      await this.throttle();
      const args = ['api', '-i', path];
      if (raw) args.push('-H', 'Accept: application/vnd.github.raw');
      if (cached?.etag) args.push('-H', `If-None-Match: ${cached.etag}`);
      let out; let failed = null;
      this.requests++;
      try {
        out = (await this.exec('gh', args, { maxBuffer: 64 << 20 })).stdout;
      } catch (e) {
        out = e.stdout || ''; failed = e;
      }
      const { status, headers, body } = parseInclude(out);
      if (status === 304 && cached) return cached.value;
      if (status === 404) { this.cache?.set(key, { value: null }); return null; }
      if (status >= 200 && status < 300) {
        const value = raw ? body : JSON.parse(body || 'null');
        this.cache?.set(key, { etag: headers.etag, value });
        return value;
      }
      const retryable = status === 403 || status === 429 || status >= 500 || status === 0;
      if (!retryable || attempt >= this.maxRetries) {
        throw new Error(`gh api ${path}: HTTP ${status} ${failed ? failed.message.split('\n')[0] : ''}`);
      }
      const ra = Number(headers['retry-after']);
      const reset = Number(headers['x-ratelimit-reset']);
      let ms = ra > 0 ? ra * 1000 : 2 ** attempt * 2000;
      if (headers['x-ratelimit-remaining'] === '0' && reset) ms = Math.max(ms, reset * 1000 - Date.now() + 1000);
      this.log(`gh ${path}: HTTP ${status}, retry in ${Math.round(ms / 1000)} s`);
      await sleep(Math.min(ms, 15 * 60 * 1000));
    }
  }
}
