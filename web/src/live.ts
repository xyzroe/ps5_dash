// SPDX-License-Identifier: GPL-3.0-or-later
// Live updates: EventSource (/api/v1/events) when available; after repeated failures or without EventSource,
// polling GET state every 5 s with If-None-Match. The mode is shown in the header (live / polling / offline).
import { api } from './api';
import { HwDoc, ScanStatus, State, StatePatch, TaskEvent } from './types';

export type LiveMode = 'live' | 'polling' | 'offline';
export interface LiveHooks {
  full(s: State): void;          // replace the whole state
  patch(p: StatePatch): void;    // tile patches
  mode(m: LiveMode): void;
  etag(): string;
  scan?(s: ScanStatus): void;   // SSE "scan": progress / result of a scan
  task?(ev: TaskEvent): void;    // Payload Manager launch/update progress
  hw?(d: HwDoc): void;           // hardware values, only after watchHw(true)
}

const POLL_MS = 5000;

export function startLive(h: LiveHooks, opts?: { noSSE?: boolean }): { stop(): void; refresh(): void; watchHw(on: boolean): void } {
  let es: EventSource | null = null, timer: any = null, fails = 0, stopped = false, polling = false, hw = false;
  function refresh() {
    api.state(h.etag()).then(function (r) {
      if (r.status === 200 && r.data) h.full(r.data);
      if (polling) h.mode('polling');
    }, function () { h.mode('offline'); });
  }
  function poll() {
    polling = true;
    if (timer) clearInterval(timer);
    h.mode('polling');
    timer = setInterval(refresh, POLL_MS);
  }
  function connect() {
    if (stopped) return;
    const ES = (typeof window !== 'undefined' && (window as any).EventSource) as typeof EventSource | undefined;
    if (!ES || (opts && opts.noSSE)) { poll(); return; }
    es = new ES('/api/v1/events' + (hw ? '?hw=1' : ''));
    es.addEventListener('hello', function (e: any) {
      fails = 0; h.mode('live');
      let d: any = {}; try { d = JSON.parse(e.data); } catch (x) { /* ignore */ }
      if (d.etag !== h.etag()) refresh();
    });
    es.addEventListener('state', function (e: any) { try { h.patch(JSON.parse(e.data)); } catch (x) { refresh(); } });
    es.addEventListener('hw', function (e: any) { try { if (h.hw) h.hw(JSON.parse(e.data)); } catch (x) { /* ignore */ } });
    es.addEventListener('config', function () { refresh(); });
    es.addEventListener('scan', function (e: any) { if (!h.scan) return; try { h.scan(JSON.parse(e.data)); } catch (x) { /* ignore */ } });
    es.addEventListener('resync', function () { refresh(); });
    es.addEventListener('pldmgr', function () { refresh(); });
    es.addEventListener('media', function () { refresh(); });
    es.addEventListener('task', function (e: any) { try { if (h.task) h.task(JSON.parse(e.data)); } catch (x) { /* ignore */ } });
    es.onerror = function () {
      fails++;
      h.mode('offline');
      if (fails >= 3 && es) { es.close(); es = null; poll(); }   // SSE broken on this browser/network: poll instead
    };
  }
  connect();
  return {
    stop: function () { stopped = true; if (es) es.close(); if (timer) clearInterval(timer); },
    refresh: refresh,
    watchHw: function (on) { if (hw === on) return; hw = on; if (es) { es.close(); connect(); } },
  };
}
