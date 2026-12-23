# Interface audit (ux4, build 0fbfc54 → ux4)
Checked: TV 1920×1080 with D-pad and phone 390×844. Rules: only what is needed for an action is on screen; one
action — one place; every button has a label; ✕ — action, ○ — back/close, L1/R1 — between groups.

| Screen | Was | Now | Why |
|---|---|---|---|
| Header | "Online/Polling", counters "N running · N unavailable", 4 buttons (Scan, Add, Edit, Settings); on the phone — icons without labels | 3 buttons with labels: "Find services", "Add", "Settings"; the word appears only when the connection is lost | the state is visible on the tiles; "Polling" is a technical detail |
| "Edit" mode | a separate mode, buttons "Edit/Pin/Unpin" under the tile | removed; "More" on every tile (□ or right button — the same menu) | an extra mode and step |
| Tile | icon, name, address:port, "Running · 3 ms", "new", pin; discovered ones have a different set of buttons | icon, name, status, "Launch" or "Stop", "More" — the same for all | a unified model (owner's decision) |
| Tile menu | up to 9 items, different for different tiles | Open, Launch/Stop, Edit, Move, Hide (for own ones — Delete) | "Group" is in the form, pin removed |
| Home page groups | "Inactive" and unknown among the others (or hidden by a setting) | "Unrecognized (N)" collapsed at the end; ones missing for more than a day are visible only if they can be launched | fewer groups, no setting |
| Moving | ○ and ✕ both saved; on the phone — only in "Edit" | ✕ — done, ○ — return to how it was; a panel with buttons; on the phone hold and drag | predictability |
| Tile form | 8 fields with long hints, "Delete" | name, port, page, icon (and group, if groups exist); payload link and status check — in "Advanced"; "Discard my edits" is there too | usually 2–3 fields are needed |
| Confirmations | "Are you sure?", focus on "Cancel", all red | title = the action, focus on the action; red and focus on "Cancel" only if something is lost forever | ✕ — action, ○ — back |
| Settings | 9 cards, mixed up | 4: Appearance (with background and header text), Tiles (with groups and hidden), Data and maintenance, About | grouping by meaning |
| Settings: removed | Payload Manager card, check interval, "show unknown", platform, signature count, language in "About", contrast ratio, `/api/v1/diag` as text | PM status is a line in "About"; the color warning only if it is hard to read | technical details |
| Settings: buttons | "Reinstall" before the text, a different size; S/M/L; ↑ and icons without labels for groups | buttons on the right, one size; Small/Medium/Large; "Up", "Rename", "Delete" | uniform design |
| File picker | for .json the title "Picture selection", drive paths in hints | title by file type, short hints | a mistake and extra text |
| Notifications | "Saved" after every click; English technical tails | only a result not visible on screen, and errors; details in the log | noise |
| Footer | version, author, license, 2 links | "Created with ♥ by xyzroe © 2026 GPL-3.0" and "GitHub" | owner's decision |
| Focus | was lost after saving a setting, at start — on the search button | returns to the same element, at start — the first tile | D-pad |

The heart in the footer is an SVG: the console browser has no emoji font.
