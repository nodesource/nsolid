// Flags: --expose-internals
'use strict';

const common = require('../../common');
const assert = require('assert');
const { setTimeout: delay } = require('timers/promises');
const { internalBinding } = require('internal/test/binding');
const nsolid = require('nsolid');
const binding = internalBinding('nsolid_api');
const tracing = require(`./build/${common.buildType}/binding`);
const { kSpanCustom, kSpanDns } = binding.nsolid_consts;

async function waitForFlags(flags) {
  for (let i = 0; i < 500; i++) {
    if (binding.trace_flags[0] === flags) return;
    await delay(10);
  }
  assert.fail(`expected tracing flags ${flags}, got ${binding.trace_flags[0]}`);
}

async function main() {
  tracing.setupTracing(kSpanCustom);
  nsolid.start({
    otlp: 'otlp',
    otlpConfig: { url: 'http://127.0.0.1:1', protocol: 'http' },
    tracingEnabled: true,
    tracingModulesBlacklist: ~kSpanDns >>> 0,
    pauseMetrics: true,
  });
  await waitForFlags(kSpanCustom | kSpanDns);
  nsolid.start({ otlp: null });
  await waitForFlags(kSpanCustom);
  tracing.stopTracing();
  await waitForFlags(0);
}

main().then(common.mustCall());
