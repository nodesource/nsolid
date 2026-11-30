'use strict';

const assert = require('assert');
const common = require('../common.js');

const bench = common.createBenchmark(main, {
  attrs: [0, 5, 20],
  events: [0, 2],
  where: ['start', 'set'],
  n: [1e5],
}, {
  flags: ['--expose-internals', '--no-warnings'],
});

// Shaped like the attributes OpenTelemetry instrumentations set.
function makeAttributes(count) {
  const attributes = {};
  for (let i = 0; i < count; i++) {
    switch (i % 4) {
      case 0:
        attributes[`benchmark.string.${i}`] = `value-${i}`;
        break;
      case 1:
        attributes[`benchmark.int.${i}`] = i * 1000;
        break;
      case 2:
        attributes[`benchmark.double.${i}`] = i + 0.5;
        break;
      default:
        attributes[`benchmark.bool.${i}`] = (i & 1) === 1;
    }
  }
  return attributes;
}

function main({ n, attrs, events, where }) {
  assert(Number.isInteger(n) && n > 0);
  assert(where === 'start' || where === 'set');
  const binding = common.binding('nsolid_api');
  const { getApi } = require('internal/otel/core');
  const { tracerProvider } = require('internal/otel/trace');
  const api = getApi();
  const tracer = tracerProvider.getTracer('benchmark');
  binding.trace_flags[0] = binding.nsolid_consts.kSpanCustom;
  binding.trace_sample_rate[0] = 1;
  const attributes = makeAttributes(attrs);
  const keys = Object.keys(attributes);
  const options = where === 'start' ?
    { kind: api.SpanKind.SERVER, attributes } :
    { kind: api.SpanKind.SERVER };
  const eventAttributes = { 'benchmark.event': 'value' };
  const status = { code: api.SpanStatusCode.ERROR, message: 'failed' };
  let span;
  function run(count) {
    let checksum = 0;
    for (let i = 0; i < count; i++) {
      span = tracer.startSpan('benchmark', options, api.ROOT_CONTEXT);
      if (where === 'set') {
        for (let j = 0; j < keys.length; j++) {
          span.setAttribute(keys[j], attributes[keys[j]]);
        }
      }
      for (let j = 0; j < events; j++) {
        span.addEvent('benchmark.event', eventAttributes);
      }
      span.setStatus(status);
      span.end();
      checksum ^= span.spanIdLow;
    }
    return checksum;
  }

  run(Math.min(n, 1e4));
  bench.start();
  const checksum = run(n);
  bench.end(n);
  assert(Number.isInteger(checksum));
  assert.strictEqual(span.ended, true);
  assert.strictEqual(span.spanContext().traceFlags, api.TraceFlags.SAMPLED);
}
