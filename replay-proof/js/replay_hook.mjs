// Replay's production stub.
//
// This is the only Replay code that ships with the program.  replayClass()
// returns the class unchanged unless a test harness installed a Replay engine
// before the module was imported, so production pays nothing per call.

/**
 * Mark a class's constructor and the named methods as Replay interception points.
 * @param {Function} cls The class.
 * @param {string[]} methods Method names to intercept.
 * @returns {Function} The class itself, or a test wrapper when an engine is installed.
 */
export function replayClass(cls, methods) {
  const engine = globalThis.__replayEngine;
  return engine ? engine.wrapClass(cls, methods) : cls;
}
