// Production: the same Stack and FixedArray, with no Replay engine installed.

import { FixedArray } from './fixedarray.mjs';
import { Stack } from './stack.mjs';

const problems = [];
const s = new Stack(10);
s.push(3);
s.push(5);
const results = [s.peek(), s.pop(), s.pop()];
if (JSON.stringify(results) !== '[5,5,3]') problems.push(`results ${JSON.stringify(results)}, expected [5,5,3]`);
for (const name of ['set', 'get']) {
  if (FixedArray.prototype[name].__replayWrapped) problems.push(`FixedArray.${name} is wrapped`);
}
if (globalThis.__replayEngine !== undefined) problems.push('a Replay engine is installed');
console.log(problems.length ? problems.join('; ')
  : 'OK: results [5, 5, 3]; FixedArray methods are the originals; no engine installed');
process.exit(problems.length ? 1 : 0);
