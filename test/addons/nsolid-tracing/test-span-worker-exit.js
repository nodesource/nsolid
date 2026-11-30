'use strict';

// Spans still open on a worker that exits are reported when it exits, not
// when the process does.

const common = require('../../common');
const assert = require('assert');

if (process.argv[2] === 'child') {
  const fixtures = require('../../common/fixtures');
  const { Worker } = require('worker_threads');
  const addon = require(`./build/${common.buildType}/binding`);
  const { setupNSolid } = require('./utils');
  const api = require(require.resolve('@opentelemetry/api',
                                      { paths: [fixtures.fixturesDir] }));
  addon.skipExpectedTracesCheck();
  setupNSolid({ lookup: false }, common.mustCall(() => {
    assert.ok(require('nsolid').otel.register(api));
    const tracer = api.trace.getTracer('worker-exit');
    const open = tracer.startSpan('main-open');
    const worker = new Worker(`
      const fixtures = require(${JSON.stringify(require.resolve('../../common/fixtures'))});
      const api = require(require.resolve('@opentelemetry/api',
                                          { paths: [fixtures.fixturesDir] }));
      require('nsolid').otel.register(api);
      api.trace.getTracer('worker-exit').startSpan('worker-open');
      api.trace.getTracer('worker-exit').startSpan('worker-ended').end();
    `, { eval: true });
    worker.on('exit', common.mustCall(() => {
      // Reported after the worker's spans, while the main thread runs on.
      tracer.startSpan('after-worker').end();
      setTimeout(common.mustCall(() => open.end()), 500);
    }));
  }));
} else {
  const { spawnSync } = require('child_process');
  const addon = require(`./build/${common.buildType}/binding`);
  const child = spawnSync(process.execPath, [__filename, 'child'],
                          { encoding: 'utf8' });
  assert.strictEqual(child.status, 0, child.stderr);
  const spans = [...child.stderr.matchAll(/got_trace: (\{[\s\S]*?\n\})/g)]
    .map((match) => JSON.parse(match[1]));
  const byName = Object.fromEntries(spans.map((span, i) => [span.name,
                                                            { ...span, i }]));
  assert.deepStrictEqual(
    Object.entries(byName).map(([name, { end_reason }]) => [name, end_reason])
      .sort(),
    [
      ['after-worker', addon.kSpanEndOk],
      ['main-open', addon.kSpanEndOk],
      ['worker-ended', addon.kSpanEndOk],
      ['worker-open', addon.kSpanEndExit],
    ]);
  // The worker's open span is ended when the worker exits, not when the
  // process does, and its records queued before that are processed first.
  assert.ok(byName['worker-ended'].i < byName['worker-open'].i);
  assert.ok(byName['worker-open'].i < byName['main-open'].i);
  assert.ok(byName['worker-open'].end < byName['main-open'].end);
  assert.notStrictEqual(byName['worker-open'].thread_id,
                        byName['main-open'].thread_id);
}
