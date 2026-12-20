// SPDX-License-Identifier: GPL-3.0-or-later
// PS5 browser controller -> keyboard events, measured with probe S4 on 12.60 (docs/probe-12.60-0bf6fe7.json).
// Use key / keyCode, never code: the console sends code = "Unidentified".
//   D-pad      ArrowUp/Down/Left/Right  keyCode 38/40/37/39
//   Circle     Escape  27               -> back
//   Cross      NO key event: a native click on the focused element (so every control must be a real
//              button/a/input, or have tabindex=0 and a click handler)
//   Square     F2  113                  -> tile menu / move
//   Options    F3  114                  left to the browser (its own menu; the app never handles it, owner ux3)
//   L1 / R1    F5  116 / F6  117        -> previous / next group
//   L2 / R2    F7  118 / F8  119        (not used yet)
//   Triangle   not seen
// Enter (13) still means "activate" for real keyboards.
export type KeyAction = 'up' | 'down' | 'left' | 'right' | 'ok' | 'back' | 'menu' | 'prev' | 'next' | 'l2' | 'r2';

const BY_KEY: { [k: string]: KeyAction } = {
  ArrowUp: 'up', ArrowDown: 'down', ArrowLeft: 'left', ArrowRight: 'right', Up: 'up', Down: 'down', Left: 'left', Right: 'right',
  Enter: 'ok', Escape: 'back', Esc: 'back', F2: 'menu', F5: 'prev', F6: 'next', F7: 'l2', F8: 'r2',
};
const BY_CODE: { [k: number]: KeyAction } = {
  38: 'up', 40: 'down', 37: 'left', 39: 'right', 13: 'ok', 27: 'back', 113: 'menu', 116: 'prev', 117: 'next', 118: 'l2', 119: 'r2',
};

/** action for a keydown, or null. Pure (takes only key and keyCode): tested without a DOM. */
export function keyAction(e: { key?: string; keyCode?: number }): KeyAction | null {
  return (e.key && BY_KEY[e.key]) || (e.keyCode && BY_CODE[e.keyCode]) || null;
}

export function isDir(a: KeyAction | null): a is 'up' | 'down' | 'left' | 'right' {
  return a === 'up' || a === 'down' || a === 'left' || a === 'right';
}
