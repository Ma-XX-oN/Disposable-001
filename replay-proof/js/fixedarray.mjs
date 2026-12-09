// FixedArray: the provider (dependency) in the Replay proof.

import { replayClass } from './replay_hook.mjs';

/** A fixed-size array of numbers. */
class FixedArray {
  /** @param {number} n Number of elements. */
  constructor(n) { this.data = new Array(n).fill(0); }

  /** @param {number} i Index. @param {number} v Value. */
  set(i, v) { this.data[i] = v; }

  /** @param {number} i Index. @returns {number} The element. */
  get(i) { return this.data[i]; }
}

const Exported = replayClass(FixedArray, ['set', 'get']);
export { Exported as FixedArray };
