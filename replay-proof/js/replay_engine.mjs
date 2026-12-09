// Replay's test-only engine for the proof (never shipped).
//
// Implements the subset of REPLAY.md the proof needs: one recording per API
// instance, a claims directory, playback of unclaimed functions, verification
// of claimed ones, the end check, and the result file.

import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const ENGINE_FILES = new Set(['replay_engine.mjs', 'replay_hook.mjs']);

/** Private control flow: unwinds the consumer after the first FAIL. */
class Stop extends Error {}

/** @returns {[object, object[]]} The configuration record and the interactions. */
function loadRecording(file) {
  const records = fs.readFileSync(file, 'utf8').split(/\r?\n/)
    .filter((l) => l.trim()).map((l) => JSON.parse(l));
  return [records[0], records.slice(1)];
}

/** @returns {Map<string, string>} Function id to the claim file naming it. */
function loadClaims(dir) {
  const claims = new Map();
  for (const name of fs.readdirSync(dir).sort()) {
    if (!name.endsWith('.txt')) continue;
    for (const line of fs.readFileSync(path.join(dir, name), 'utf8').split(/\r?\n/)) {
      const fid = line.trim();
      if (!fid) continue;
      if (claims.has(fid)) throw new Error(`${fid} is claimed in both ${claims.get(fid)} and ${name}`);
      claims.set(fid, name);
    }
  }
  return claims;
}

/** @returns {object[]} Stack frames outside Replay, innermost first. */
function callerFrames() {
  const frames = [];
  for (const line of (new Error().stack || '').split('\n').slice(1)) {
    const m = line.match(/at (?:(.+?) \()?(.+?):(\d+):(\d+)\)?$/);
    if (!m) continue;
    let file = m[2];
    if (file.startsWith('file:')) file = fileURLToPath(file);
    if (ENGINE_FILES.has(path.basename(file))) continue;
    frames.push({ file, line: Number(m[3]), column: Number(m[4]), function: m[1] || null });
  }
  return frames;
}

const same = (a, b) => JSON.stringify(a ?? null) === JSON.stringify(b ?? null);
const describe = (r) => `${r.fn}(${(r.pargs || []).map((a) => JSON.stringify(a)).join(', ')})`;

/** Write the result file named by REPLAY_RESULT. */
export function writeResult(result) {
  fs.writeFileSync(process.env.REPLAY_RESULT, JSON.stringify(result, null, 2));
}

/** Playback and verification state for one recording. */
export class Engine {
  constructor(recordingPath, claimsDir) {
    [this.config, this.interactions] = loadRecording(recordingPath);
    this.claims = loadClaims(claimsDir);
    this.cursor = 0;
    this.depth = 0;
    this.vars = new Map();
    this.realCalls = 0;
    this.playedBack = 0;
    this.failure = null;
  }

  // -- interception (usage side) ------------------------------------------

  /** Wrap a class's constructor and methods; called by replayClass(). */
  wrapClass(cls, methods) {
    const engine = this;
    const clsName = cls.name;
    for (const m of methods) {
      const original = cls.prototype[m];
      const wrapper = function (...args) {
        return engine.call(clsName, m, (self) => original.apply(self, args), this, args);
      };
      wrapper.__replayWrapped = original;
      cls.prototype[m] = wrapper;
    }
    return new Proxy(cls, {
      construct(target, args) {
        let made;
        engine.call(clsName, '__init__', () => { made = Reflect.construct(target, args); return made; },
          null, args, () => made ?? Object.create(target.prototype));
        return engine.lastConstructed;
      },
    });
  }

  fail(reason, message, expected, actual, stack = true) {
    this.failure = { reason, message, interaction: this.cursor + 1 };
    if (expected !== undefined) this.failure.expected = expected;
    if (actual !== undefined) this.failure.actual = actual;
    this.failure.stack = stack ? callerFrames() : [];
    throw new Stop();
  }

  /**
   * Handle one intercepted call: play it back or verify it.
   * For a constructor, self is null and instance() yields the object to bind.
   */
  call(clsName, fn, runReal, self, args, instance) {
    const ctor = fn === '__init__';
    if (this.depth > 0) return runReal(self); // inside claimed code
    const fid = `${clsName}.${fn}`;
    const actual = { fn, pargs: args };
    if (this.cursor >= this.interactions.length) {
      this.fail('extra_interaction', `${clsName}.${describe(actual)} called after the recording ended`, undefined, actual);
    }
    const exp = this.interactions[this.cursor];
    if (ctor) {
      if (exp.obj !== clsName || exp.fn !== '__init__') {
        this.fail('call_mismatch', `expected ${describe(exp)}, got ${clsName}.${describe(actual)}`, exp, actual);
      }
    } else {
      const v = exp.obj && exp.obj.var;
      if (exp.fn !== fn || v === undefined || this.vars.get(v) !== self) {
        this.fail('call_mismatch', `expected ${describe(exp)}, got ${clsName}.${describe(actual)}`, exp, actual);
      }
    }
    if (!same(exp.pargs || [], args)) {
      this.fail('argument_mismatch', `${clsName}.${exp.fn} expected ${describe(exp)}, got ${describe(actual)}`,
        { fn: exp.fn, pargs: exp.pargs || [] }, actual);
    }
    let result;
    let raised = null;
    if (this.claims.has(fid)) {
      this.depth += 1;
      try {
        result = runReal(self);
      } catch (e) {
        if (e instanceof Stop) throw e;
        if (exp.exception === e?.constructor?.name) raised = e;
        else this.fail('exception_mismatch', `${fid} threw ${e?.constructor?.name}`, exp);
      } finally {
        this.depth -= 1;
      }
      this.realCalls += 1;
      if (!ctor && !('exception' in exp) && !same(exp.result, result)) {
        this.fail('result_mismatch', `${fid} expected ${JSON.stringify(exp.result)}, got ${JSON.stringify(result)}`,
          exp, { ...actual, result });
      }
    } else {
      this.playedBack += 1;
      result = ctor ? undefined : exp.result;
      if ('exception' in exp) raised = Object.assign(new Error(exp.exception), { name: exp.exception });
    }
    if (ctor) {
      const obj = instance();
      this.vars.set(exp.ctor.var, obj);
      this.lastConstructed = obj;
    }
    this.cursor += 1;
    if (raised) throw raised;
    return result;
  }

  /** Run the consumer scenario, then the end check; return the result. */
  run(scenario) {
    try {
      scenario();
    } catch (e) {
      if (!(e instanceof Stop)) throw e;
    }
    if (!this.failure && this.cursor < this.interactions.length) {
      const exp = this.interactions[this.cursor];
      this.failure = { reason: 'missing_interaction', message: `${describe(exp)} was never called`,
        interaction: this.cursor + 1, expected: exp, stack: [] };
    }
    return this.result();
  }

  // -- implementation side -------------------------------------------------

  /** Drive the recording straight into the real classes. */
  verifyImplementation(classes) {
    const owners = new Map();
    try {
      for (const exp of this.interactions) {
        const clsName = typeof exp.obj === 'string' ? exp.obj : owners.get(exp.obj.var);
        const fid = `${clsName}.${exp.fn}`;
        if (!this.claims.has(fid)) this.fail('unclaimed_function', `${fid} is not claimed`, exp, undefined, false);
        let result;
        try {
          if (exp.fn === '__init__') {
            this.vars.set(exp.ctor.var, new classes[clsName](...(exp.pargs || [])));
            owners.set(exp.ctor.var, clsName);
          } else {
            const obj = this.vars.get(exp.obj.var);
            result = obj[exp.fn](...(exp.pargs || []));
          }
        } catch (e) {
          if (e instanceof Stop) throw e;
          if (exp.exception !== e?.constructor?.name) {
            this.fail('exception_mismatch', `${fid} threw ${e?.constructor?.name}`, exp, undefined, false);
          }
        }
        this.realCalls += 1;
        if (exp.fn !== '__init__' && !('exception' in exp) && !same(exp.result, result)) {
          this.fail('result_mismatch', `${fid} expected ${JSON.stringify(exp.result)}, got ${JSON.stringify(result)}`,
            exp, { result }, false);
        }
        this.cursor += 1;
      }
    } catch (e) {
      if (!(e instanceof Stop)) throw e;
    }
    return this.result();
  }

  /** @returns {object} The result object for REPLAY_RESULT. */
  result() {
    return {
      status: this.failure ? 'FAIL' : 'PASS',
      verified: this.cursor,
      expected_interactions: this.interactions.length,
      real_calls: this.realCalls,
      played_back: this.playedBack,
      ...(this.failure || {}),
    };
  }
}
