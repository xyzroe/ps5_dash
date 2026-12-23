# M0 — owner checklist (PS5 12.60, ≈30 min)

Artifact: `build/ps5-dash-probe.elf` (sha256 — in the agent's hand-off / `build/build.sh`). There is also `build/ps5-dash.elf`
(hello without /probe) — it can be used to check the replacement of copies (item 3).

All buttons on the page write their result to the report; "Yes/No" answers are saved on the console immediately.
If something hangs — that is the result: restart the console and write in "Notes" after which button.

## 1. Loading (5 min)
- [ ] Load `ps5-dash-probe.elf` via elfldr (`:9021`). The notification `ps5-dash-probe …: http://<ip>:10000/probe` appeared.
- [ ] Open `http://127.0.0.1:10000/probe` in the PS5 browser → a page with a "Run all" button.
- [ ] From the phone open `http://<console-ip>:10000/probe`.
- [ ] Load the same ELF via Payload Manager → the notification again, the page works, the port is **the same 10000**
      (the old copy yielded the port). In Payload Manager "Active processes" — one copy.
- [ ] On the page tick the "Checklist" block: elfldr / PM / one copy / phone.

## 2. Automatic checks (3 min)
- [ ] "Run all" (on the PS5). Within ≤40 s S1, S2a, S2b, S7, S8 have a status (PASS/FAIL/SKIP/TIMEOUT), the console is alive.
  - S1: compare the process list with the payloads actually running (names).
  - S2a/S2b: whether the ports of known services are present (Transmission 9091, PM 8084, elfldr 9021, ftpsrv 2121/1337 …).
    TIMEOUT is acceptable — it is the answer "this cannot be done on the console"; what matters is that the console and the page did not crash.
  - S7: console language (optional). S8: Payload Manager's response (`info`/`status`); if PM is not running — FAIL.
- [ ] Check that after S2 elfldr still accepts an ELF (load any ELF or probe again).

## 3. S3 — WebKit (3 min)
- [ ] The table is filled in automatically. Answer the 5 visual questions (grid, gaps, orange bar,
      undistorted circle, file picker dialog).

## 4. S4 — gamepad buttons (3 min)
- [ ] "Start" → press as prompted: ↑ ↓ ← → ✕ ○ □ △ Options L1 R1 L2 R2. A button that does not respond
      is skipped after 10 s. If ○ took you off the page — come back and write it in "Notes".

## 5. S6 — DASH10000 shortcut (5 min)
- [ ] "Create" → did a "PS5 Dash" shortcut with a temporary icon appear on the home screen? → the "appeared" question.
- [ ] Open the shortcut from the home screen (or the "Open" button) → did `http://127.0.0.1:10000/` (hello) open? → the "opened" question.
- [ ] Return to `/probe`, "Remove" → did the shortcut disappear? → the "disappeared" question.
- [ ] If any S6 button hung the system — write that down (decision: a helper process instead of in-process).

## 6. S5 — SSE (≥10 min, in parallel with the rest)
- [ ] Leave `/probe` open on the PS5 for ≥10 min: the event counter grows, the line `PASS ≥10 min` is visible.
- [ ] Rest mode: put the console to sleep for 1–2 min, wake it, return to the browser → are events flowing again? → the question.
      (The payload may not survive rest mode — then note it as such.)

## 7. Report
- [ ] "Download report" (more reliable from a phone/PC; on the PS5 the download may not work — then "Show report").
      The report contains data from both the PS5 and the phone. A copy on the console: `/data/ps5-dash/probe-report.json`.
- [ ] Put the file as `docs/probe-12.60.json` (or send it to the agent). Log: `/data/ps5-dash/log/ps5-dash-probe.log`.

## What is decided from the report
S1 → level A; S2 → A' or port scan only; S3 → `docs/WEBKIT.md` and polyfills; S4 → spatial-nav/menu;
S5 → SSE or polling; S6 → in-process shortcut or helper; S7 → auto language; S8 → PM buttons in M4.
