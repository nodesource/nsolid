'use strict';

const common = require('../common');
const assert = require('assert');
const { performance } = require('perf_hooks');

let previous = performance.eventLoopUtilization();
let remaining = 3;

setTimeout(common.mustCall(sample), 20);

function sample() {
  const before = performance.eventLoopUtilization();
  if (before.idle <= previous.idle)
    return setTimeout(common.mustCall(sample), 20);

  // A completed wait must stop counting idle time before JavaScript runs.
  const end = performance.now() + 50;
  while (performance.now() < end);

  const after = performance.eventLoopUtilization();
  const delta = performance.eventLoopUtilization(after, before);
  assert.strictEqual(delta.idle, 0);
  assert.ok(delta.active >= 50, `active: ${delta.active}`);
  assert.strictEqual(delta.utilization, 1);

  previous = after;
  if (--remaining > 0)
    setTimeout(common.mustCall(sample), 20);
}
