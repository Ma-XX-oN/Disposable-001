// Stack: the consumer in the Replay proof, built on FixedArray.

import { FixedArray } from './fixedarray.mjs';

/** A stack that stores its items in a FixedArray and keeps its own count. */
export class Stack {
  /** @param {number} capacity Maximum number of items. */
  constructor(capacity) {
    this.arr = new FixedArray(capacity);
    this.n = 0;
  }

  /** @param {number} v Item to push. */
  push(v) {
    this.arr.set(this.n, v); // PUSH-SET
    this.n += 1;
  }

  /** @returns {number} The removed top item. */
  pop() {
    this.n -= 1;
    return this.arr.get(this.n);
  }

  /** @returns {number} The top item. */
  peek() { return this.arr.get(this.n - 1); }

  /** @returns {number} Number of items. */
  size() { return this.n; }
}
