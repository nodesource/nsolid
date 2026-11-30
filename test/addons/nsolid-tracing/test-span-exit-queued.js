'use strict';

// Span records still queued when a thread exits are processed before its open
// spans are ended: an ended span keeps its end reason and a span that has only
// started is still reported, even after a burst of records. A worker is used
// because the process goes on running after it exits, so nothing is lost to
// process teardown.

const common = require('../../common');
const assert = require('assert');

const kBurst = 1000;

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
    const worker = new Worker(`
      const fixtures = require(${JSON.stringify(require.resolve('../../common/fixtures'))});
      const api = require(require.resolve('@opentelemetry/api',
                                          { paths: [fixtures.fixturesDir] }));
      require('nsolid').otel.register(api);
      const tracer = api.trace.getTracer('exit-queued');
      for (let i = 0; i < ${kBurst}; i++) {
        tracer.startSpan('ended').end();
      }
      tracer.startSpan('open');
    `, { eval: true });
    // Leave the N|Solid thread time to report the worker's spans.
    worker.on('exit', common.mustCall(() => setTimeout(() => {}, 1000)));
  }));
} else {
  const { spawnSync } = require('child_process');
  const fs = require('fs');
  const tmpdir = require('../../common/tmpdir');
  const addon = require(`./build/${common.buildType}/binding`);
  // The spans are printed from the N|Solid thread to stderr. A file, unlike a
  // non-blocking pipe, takes all of the output.
  tmpdir.refresh();
  const file = tmpdir.resolve('stderr.txt');
  const fd = fs.openSync(file, 'w');
  const child = spawnSync(process.execPath, [__filename, 'child'],
                          { stdio: ['ignore', 'inherit', fd] });
  fs.closeSync(fd);
  const stderr = fs.readFileSync(file, 'utf8');
  assert.strictEqual(child.status, 0, stderr);
  const spans = [...stderr.matchAll(/got_trace: (\{[\s\S]*?\n\})/g)]
    .map((match) => JSON.parse(match[1]));
  const ended = spans.filter(({ name }) => name === 'ended');
  assert.strictEqual(ended.length, kBurst);
  for (const span of ended) {
    assert.strictEqual(span.end_reason, addon.kSpanEndOk);
  }
  const open = spans.filter(({ name }) => name === 'open');
  assert.deepStrictEqual(open.map(({ end_reason }) => end_reason),
                         [addon.kSpanEndExit]);
}
