// Implementation side: drives the recording straight into the real FixedArray.

import { Engine, writeResult } from './replay_engine.mjs';

let result;
try {
  const engine = new Engine(process.env.REPLAY_RECORDING, process.env.REPLAY_CLAIMS);
  const { FixedArray } = await import('./fixedarray.mjs'); // no engine installed
  result = engine.verifyImplementation({ FixedArray });
} catch (e) {
  result = { status: 'ERROR', reason: 'harness_error', message: String(e?.stack ?? e) };
}
writeResult(result);
process.exit({ PASS: 0, FAIL: 1 }[result.status] ?? 2);
