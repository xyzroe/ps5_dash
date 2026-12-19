// SPDX-License-Identifier: GPL-3.0-or-later
// Stage B rules: find listening ports in README / source lines / binary strings. No LLM.

// Server API markers: a file containing one of these "serves" something.
export const SERVER_API_RE = /\b(?:listen\s*\(|bind\s*\(|accept\s*\(|MHD_start_daemon|mg_http_listen|mg_bind|httplib::Server|createServer|\.listen\(|uv_listen|evhttp_bind|lws_create_context|HTTPServer|socketserver|TcpListener|net\.Listen|ListenAndServe|civetweb|mongoose|microhttpd)/;

const NOT_PORT = new Set([0, 1, 2, 3, 4, 8, 16, 32, 64, 100, 128, 256, 512, 1000, 1024, 2048, 4096, 8192,
  16384, 32768, 65535, 65536, 1920, 1080, 2160, 3840, 1280, 720, 2026, 2025, 2024, 2023, 2022, 2021, 2020]);

// elfldr (9020/9021) is the loader everybody sends payloads to; mentioning it does not mean the app serves it.
export const LOADER_PORTS = new Set([9020, 9021]);

export function isPort(n) {
  return Number.isInteger(n) && n >= 20 && n <= 65535 && !NOT_PORT.has(n);
}

// Each rule: id, regex with port in group 1, where it applies, base strength.
export const RULES = [
  { id: 'define-port', re: /#\s*define\s+\w*PORT\w*\s+\(?\s*(\d{2,5})\b/i, in: 'code', strength: 3 },
  { id: 'htons', re: /htons\s*\(\s*(\d{2,5})\s*\)/, in: 'code', strength: 3 },
  { id: 'port-const', re: /(?:\b(?:\w*_)?(?:port|PORT|Port)(?:_\w*)?|\b[a-z]\w*Port|\b\w*_PORT\w*)\s*(?::\s*\w+\s*)?=\s*(\d{2,5})\b/, in: 'code', strength: 2 },
  { id: 'listen-call', re: /\b(?:listen|bind|serve|start\w*server|mg_http_listen)\w*\s*\([^)]*?[:,(\s](\d{2,5})\b/i, in: 'code', strength: 2 },
  { id: 'url-local', re: /https?:\/\/(?:127\.0\.0\.1|localhost|0\.0\.0\.0|\{?host\}?|\[?ps5[\w-]*ip\]?|<[^>]*ip[^>]*>|\{[^}]*ip[^}]*\}|\$\{?\w*ip\w*\}?|ps5|your[\w-]*ip|x\.x\.x\.x|192\.168\.[\dx.]+)(?::(\d{2,5}))/i, in: 'any', strength: 2 },
  { id: 'readme-port', re: /\bport\s*[:=]?\s*\*{0,2}`?(\d{2,5})\b/i, in: 'readme', strength: 2 },
  { id: 'readme-colon', re: /(?:^|[\s(`])(?:\w[\w.-]*)?:(\d{4,5})\b(?![\d.:])/, in: 'readme', strength: 1 },
  { id: 'strings-url', re: /https?:\/\/(?:127\.0\.0\.1|localhost|0\.0\.0\.0|%s):(\d{2,5})/, in: 'strings', strength: 1 },
  { id: 'strings-port', re: /\bport\s*[:=]?\s*(\d{2,5})\b/i, in: 'strings', strength: 1 },
];

export function guessProto(port, text) {
  const t = String(text).toLowerCase();
  if (/\bsftp|\bssh\b/.test(t) || port === 22) return { proto: 'tcp', kind: 'ssh' };
  if (/\bftp\b/.test(t) || port === 21 || port === 2121) return { proto: 'tcp', kind: 'ftp' };
  if (/telnet|shell/.test(t) || port === 2323) return { proto: 'tcp', kind: 'telnet' };
  if (/\budp\b|sock_dgram/.test(t)) return { proto: 'udp', kind: 'udp' };
  if (/https?:\/\/|\bhttp\b|web|html|rest|json|mhd_|mg_http|httplib/.test(t)) return { proto: 'tcp', kind: 'http' };
  return { proto: 'tcp', kind: 'tcp' };
}

/**
 * Scan one file's text. kind: 'readme' | 'code' | 'strings'.
 * Returns evidence rows without titleid/version (caller adds them).
 */
export function scanText(text, file, kind, { serverFile = null } = {}) {
  const rows = [];
  const lines = String(text).split(/\r?\n/);
  const hasServer = serverFile ?? SERVER_API_RE.test(text);
  for (let i = 0; i < lines.length; i++) {
    const line = lines[i];
    if (line.length > 400) continue; // minified / data blobs
    for (const rule of RULES) {
      if (rule.in !== 'any' && rule.in !== kind) continue;
      const g = new RegExp(rule.re.source, rule.re.flags.includes('g') ? rule.re.flags : rule.re.flags + 'g');
      let m;
      while ((m = g.exec(line))) {
        const port = Number(m[1]);
        if (!isPort(port)) continue;
        if (rule.id === 'readme-colon' && /\d+\.\d+\.\d+:/.test(line) === false && !/port|http|ip|connect|open|browser|:\s*$/i.test(line)) continue;
        const ctx = lines.slice(Math.max(0, i - 2), i + 3).join(' ');
        const { proto, kind: svc } = guessProto(port, ctx);
        rows.push({ port, proto, svc, file: `${file}:${i + 1}`, snippet: line.trim().slice(0, 200),
          rule: rule.id, strength: rule.strength, where: kind, server_file: kind === 'code' ? hasServer : false });
      }
    }
  }
  return rows;
}

const CODE_EXT = /\.(c|cc|cpp|cxx|h|hh|hpp|hxx|inc|m|mm|rs|go|py|js|mjs|cjs|ts|java|kt|cs|lua|zig|swift|sh|cmake|toml|ini|cfg|conf|json|ya?ml)$/i;
const SKIP_DIR = /(^|\/)(\.git|node_modules|third[_-]?party|vendor|external|extern|deps|libs?\/[^/]+\/(?:test|doc)|subprojects|\.github|docs?\/api)(\/|$)/i;

export function classifyPath(p) {
  if (SKIP_DIR.test(p)) return null;
  const base = p.split('/').pop();
  if (/^readme(\.\w+)?$/i.test(base) || /\.md$/i.test(base)) return 'readme';
  if (CODE_EXT.test(base) || /^Makefile$|^CMakeLists\.txt$/.test(base)) return 'code';
  return null;
}
