// Usage side: runs the real Stack against the recorded FixedArray.

import { Engine, writeResult } from './replay_engine.mjs';

/** The consumer code under test; Replay checks its FixedArray calls. */
function scenario(Stack) {
  const s = new Stack(10);
  s.push(3);
  s.push(5);
  s.peek();
  s.pop();
  s.pop();
}

let result;
try {
  const engine = new Engine(process.env.REPLAY_RECORDING, process.env.REPLAY_CLAIMS);
  globalThis.__replayEngine = engine;
  const { Stack } = await import('./stack.mjs'); // after the engine is installed
  result = engine.run(() => scenario(Stack));
} catch (e) {
  result = { status: 'ERROR', reason: 'harness_error', message: String(e?.stack ?? e) };
}
writeResult(result);
process.exit({ PASS: 0, FAIL: 1 }[result.status] ?? 2);
