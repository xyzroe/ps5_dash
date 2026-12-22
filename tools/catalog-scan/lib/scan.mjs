// SPDX-License-Identifier: GPL-3.0-or-later
// Stage B: scan one record. Sources first (shallow clone at the version tag into a fresh
// empty dir under the work dir, never executed); release artifact + `strings` only as fallback.

import fs from 'node:fs';
import path from 'node:path';
import crypto from 'node:crypto';
import { execFile } from 'node:child_process';
import { promisify } from 'node:util';
import { scanText, classifyPath, SERVER_API_RE } from './rules.mjs';
import { extractTitles, extractProcs, extractNameDefs } from './fingerprint.mjs';

const run = promisify(execFile);
const MAX_FILES = 6000;
const MAX_SIZE = 512 * 1024;

export function walk(dir, rel = '', out = []) {
  if (out.length >= MAX_FILES) return out;
  let ents;
  try { ents = fs.readdirSync(path.join(dir, rel), { withFileTypes: true }); } catch { return out; }
  for (const e of ents) {
    const p = rel ? `${rel}/${e.name}` : e.name;
    if (e.isSymbolicLink()) continue;
    if (e.isDirectory()) { if (e.name !== '.git' && e.name !== 'node_modules') walk(dir, p, out); }
    else if (e.isFile()) out.push(p);
    if (out.length >= MAX_FILES) break;
  }
  return out;
}

/** Scan a source tree. Returns { rows, hasServerApi, serverFiles, files, titles, procs }. */
export function scanTree(dir) {
  const rows = [];
  const serverFiles = [];
  const titles = []; const procs = []; const defs = {};
  const files = walk(dir);
  for (const f of files) {
    const kind = classifyPath(f);
    const html = /\.html?$/i.test(f);
    if (!kind && !html) continue;
    const full = path.join(dir, f);
    let st; try { st = fs.statSync(full); } catch { continue; }
    if (st.size > MAX_SIZE) continue;
    const text = fs.readFileSync(full, 'utf8');
    if (text.includes('\u0000')) continue;
    titles.push(...extractTitles(text, f));
    if (!kind) continue;
    if (kind === 'code') { procs.push(...extractProcs(text, f)); extractNameDefs(text, defs); }
    const isServer = kind === 'code' && SERVER_API_RE.test(text);
    if (isServer) serverFiles.push(f);
    rows.push(...scanText(text, f, kind, { serverFile: isServer }));
  }
  return { rows, hasServerApi: serverFiles.length > 0, serverFiles: serverFiles.slice(0, 20), files: files.length, titles: titles.slice(0, 40),
    procs: procs.map((p) => (p.ref ? { name: defs[p.ref], file: p.file } : p)).filter((p) => p.name).slice(0, 10) };
}

export function tagCandidates(version) {
  if (!version) return [];
  const v = String(version);
  const c = [v, v.startsWith('v') ? v.slice(1) : `v${v}`];
  return [...new Set(c)];
}

async function tryClone(url, dest, branch) {
  fs.rmSync(dest, { recursive: true, force: true });
  fs.mkdirSync(dest, { recursive: true });
  const args = ['clone', '--quiet', '--depth', '1', '--no-tags', '--filter=blob:limit=1m'];
  if (branch) args.push('--branch', branch);
  args.push(url, dest);
  try {
    await run('git', args, { timeout: 180000, env: { ...process.env, GIT_TERMINAL_PROMPT: '0', GIT_LFS_SKIP_SMUDGE: '1' } });
    return true;
  } catch { return false; }
}

/** Clone source_repo at the version tag (fallback default branch). Returns { dir, ref } or null. */
export async function cloneSource(r, workDir) {
  if (!r.repo) return null;
  const dest = path.join(workDir, 'src', (r.titleid || r.pm_id || r.repo).replace(/[^\w.-]+/g, '_'));
  const url = `https://github.com/${r.repo}.git`;
  for (const t of tagCandidates(r.version)) if (await tryClone(url, dest, t)) return { dir: dest, ref: t };
  if (await tryClone(url, dest, null)) return { dir: dest, ref: 'HEAD' };
  fs.rmSync(dest, { recursive: true, force: true });
  return null;
}

/** Fallback: download artifact, verify sha256, unpack zip, `strings` on binaries. */
export async function scanArtifact(r, workDir, { fetchImpl = fetch } = {}) {
  if (!r.artifact_url) return null;
  const base = path.join(workDir, 'art', (r.titleid || r.pm_id || 'x').replace(/[^\w.-]+/g, '_'));
  fs.rmSync(base, { recursive: true, force: true });
  fs.mkdirSync(path.join(base, 'x'), { recursive: true });
  const res = await fetchImpl(r.artifact_url);
  if (!res.ok) return { error: `download HTTP ${res.status}` };
  const buf = Buffer.from(await res.arrayBuffer());
  const sha = crypto.createHash('sha256').update(buf).digest('hex');
  if (r.sha256 && sha !== r.sha256.toLowerCase()) return { error: 'sha256 mismatch' };
  const file = path.join(base, 'artifact.bin');
  fs.writeFileSync(file, buf);
  let targets = [file];
  if (buf.subarray(0, 2).toString() === 'PK') {
    try { await run('unzip', ['-qq', '-o', file, '-d', path.join(base, 'x')], { timeout: 120000 }); } catch { /* partial */ }
    targets = walk(path.join(base, 'x')).filter((f) => /\.(elf|self|prx|sprx|bin)$|eboot/i.test(f))
      .map((f) => path.join(base, 'x', f));
  }
  const rows = [];
  for (const t of targets.slice(0, 20)) {
    let out = '';
    try { out = (await run('strings', ['-n', '6', t], { maxBuffer: 256 << 20 })).stdout; } catch { continue; }
    rows.push(...scanText(out, `artifact:${path.basename(t)}`, 'strings'));
  }
  return { rows, hasServerApi: false, sha256: sha };
}
