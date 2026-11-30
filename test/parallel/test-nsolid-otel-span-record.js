// Flags: --expose-internals --no-warnings
'use strict';

// What lib/internal/otel/trace.js sends for each sampled span: a start record
// with what is known at start, and an end record with what changed after.

const common = require('../common');
const assert = require('assert');
const fixtures = require('../common/fixtures');
const { internalBinding } = require('internal/test/binding');
const { decodeSpanRecord } = require('../common/nsolid-span-record');
const { kStartSpan } = require('internal/otel/core');
const { tracerProvider } = require('internal/otel/trace');

const binding = internalBinding('nsolid_api');
const c = binding.nsolid_consts;
const api = require(require.resolve('@opentelemetry/api',
                                    { paths: [fixtures.fixturesDir] }));
require('nsolid').otel.register(api);

binding.trace_flags[0] = c.kSpanCustom;
binding.trace_sample_rate[0] = 1;
const records = [];
binding.pushSpanRecord = common.mustCallAtLeast((nums, count, strings) => {
  assert.ok(nums instanceof Float64Array);
  records.push(decodeSpanRecord(c, nums, count, strings));
});

const tracer = tracerProvider.getTracer('span-record');

function entries(record) {
  return record.entries.map(({ tag, ...rest }) => [tag, rest]);
}

// Start records carry the name, kind, attributes and links given at start.
{
  const linked = tracer.startSpan('linked');
  const span = tracer.startSpan('start', {
    kind: api.SpanKind.CLIENT,
    attributes: { 'a': 'x', 'n': 1, 'b': false },
    links: [{ context: linked.spanContext(), attributes: { l: 1 } }],
  });
  assert.strictEqual(records.length, 2);
  const start = records[1];
  assert.strictEqual(start.tag, c.kSpanRecordStart);
  assert.deepStrictEqual(start.spanId, [span.spanIdHigh, span.spanIdLow]);
  assert.strictEqual(start.kind, api.SpanKind.CLIENT);
  assert.strictEqual(start.type, c.kSpanCustom);
  const [link, ...rest] = entries(start);
  assert.strictEqual(link[0], c.kSpanRecordLink);
  assert.deepStrictEqual(JSON.parse(link[1].value), {
    context: {
      traceId: linked.spanContext().traceId,
      spanId: linked.spanContext().spanId,
      traceFlags: api.TraceFlags.SAMPLED,
    },
    attributes: { l: 1 },
  });
  assert.deepStrictEqual(rest, [
    [c.kSpanRecordName, { value: 'start' }],
    [c.kSpanRecordString, { key: 'a', value: 'x' }],
    [c.kSpanRecordNumber, { key: 'n', value: 1 }],
    [c.kSpanRecordBool, { key: 'b', value: false }],
  ]);

  // The end record only carries what changed after the start.
  span.end();
  linked.end();
  const end = records[2];
  assert.strictEqual(end.tag, c.kSpanRecordEnd);
  assert.deepStrictEqual(end.spanId, start.spanId);
  assert.strictEqual(end.endReason, c.kSpanEndOk);
  assert.strictEqual(end.statusCode, 0);
  assert.ok(end.end >= start.start);
  assert.deepStrictEqual(end.entries, []);
  records.length = 0;
}

// Attributes keep what JSON.stringify() of each call used to send.
{
  const span = tracer.startSpan('attributes');
  const array = [1, 2];
  span.setAttribute('s', 'value');
  span.setAttribute('s', 'last');
  span.setAttribute('null', null);
  span.setAttribute('nan', NaN);
  span.setAttribute('array', array);
  span.setAttribute(Symbol('ignored'), 1);
  span.setAttribute(7, true);
  span.setAttributes({
    'deleted': null,
    'infinite': -Infinity,
    'undefined': undefined,
    'function': () => {},
    'object': { x: 1, y: undefined },
    'date': new Date(0),
    'unicode': '日本',
  });
  span.setAttributes(['ignored']);
  span.setAttributes('ignored');
  span.setAttributes(null);
  assert.throws(() => span.setAttribute('bigint', 1n), TypeError);
  // Values are taken when they are set.
  array.push(3);
  span.updateName('renamed');
  span.setStatus({ code: api.SpanStatusCode.ERROR, message: 'failed' });
  span.addEvent('event', { e: 1 });
  span.end();
  span.end();
  span.setAttribute('after', 'end');
  span.end();
  assert.strictEqual(records.length, 2);
  const end = records[1];
  assert.strictEqual(end.statusCode, api.SpanStatusCode.ERROR);
  const [status, name, ...rest] = entries(end);
  assert.deepStrictEqual(status, [c.kSpanRecordStatusMsg, { value: 'failed' }]);
  assert.deepStrictEqual(name, [c.kSpanRecordName, { value: 'renamed' }]);
  const event = rest.pop();
  assert.strictEqual(event[0], c.kSpanRecordEvent);
  const { name: eventName, attributes } = JSON.parse(event[1].value);
  assert.deepStrictEqual([eventName, attributes], ['event', { e: 1 }]);
  assert.deepStrictEqual(rest, [
    [c.kSpanRecordString, { key: 's', value: 'last' }],
    [c.kSpanRecordDelete, { key: 'nan' }],
    [c.kSpanRecordJson, { key: 'array', value: '[1,2]' }],
    [c.kSpanRecordBool, { key: '7', value: true }],
    [c.kSpanRecordDelete, { key: 'deleted' }],
    [c.kSpanRecordDelete, { key: 'infinite' }],
    [c.kSpanRecordJson, { key: 'object', value: '{"x":1}' }],
    [c.kSpanRecordJson, { key: 'date', value: '"1970-01-01T00:00:00.000Z"' }],
    [c.kSpanRecordString, { key: 'unicode', value: '日本' }],
  ]);
  records.length = 0;
}

// N|Solid's own attributes and end reason.
{
  const span = tracer[kStartSpan]('builtin', {
    type: c.kSpanHttpServer,
    builtinAttributes: [
      c.kSpanHttpMethod, 'GET',
      c.kSpanHttpReqUrl, 'http://localhost/',
      c.kSpanHttpMethod, undefined,
    ],
  });
  span._setBuiltinAttribute(c.kSpanHttpStatusCode, 500);
  span._setEndReason(c.kSpanEndError);
  span.end();
  span._setBuiltinAttribute(c.kSpanHttpStatusCode, 200);
  assert.strictEqual(records.length, 2);
  const [start, end] = records;
  assert.strictEqual(start.type, c.kSpanHttpServer);
  assert.deepStrictEqual(entries(start), [
    [c.kSpanRecordName, { value: 'builtin' }],
    [c.kSpanRecordBuiltinString, { type: c.kSpanHttpMethod, value: 'GET' }],
    [c.kSpanRecordBuiltinString,
     { type: c.kSpanHttpReqUrl, value: 'http://localhost/' }],
  ]);
  assert.strictEqual(end.endReason, c.kSpanEndError);
  assert.deepStrictEqual(entries(end), [
    [c.kSpanRecordBuiltinNumber, { type: c.kSpanHttpStatusCode, value: 500 }],
  ]);
  records.length = 0;
}

// A getter starting another span while the start record is collected.
{
  const attributes = {
    get nested() {
      tracer.startSpan('nested', { attributes: { inner: 'x' } }).end();
      return 'outer';
    },
  };
  const span = tracer.startSpan('outer', { attributes });
  span.end();
  assert.deepStrictEqual(records.map(({ tag }) => tag), [
    c.kSpanRecordStart, c.kSpanRecordEnd, c.kSpanRecordStart, c.kSpanRecordEnd,
  ]);
  assert.deepStrictEqual(entries(records[0]), [
    [c.kSpanRecordName, { value: 'nested' }],
    [c.kSpanRecordString, { key: 'inner', value: 'x' }],
  ]);
  assert.deepStrictEqual(entries(records[2]), [
    [c.kSpanRecordName, { value: 'outer' }],
    [c.kSpanRecordString, { key: 'nested', value: 'outer' }],
  ]);
  records.length = 0;
}

// Records larger than the initial scratch.
{
  const attributes = {};
  for (let i = 0; i < 128; i++) {
    attributes[`key${i}`] = `value${i}`;
  }
  tracer.startSpan('large', { attributes }).end();
  assert.strictEqual(records[0].entries.length, 129);
  assert.deepStrictEqual(records[0].entries[128],
                         { tag: c.kSpanRecordString, key: 'key127', value: 'value127' });
  records.length = 0;
}

// Unknown kinds become INTERNAL.
for (const kind of [5, -1, 1.5, 'server', null]) {
  tracer.startSpan('kind', { kind }).end();
  assert.strictEqual(records[0].kind, api.SpanKind.INTERNAL);
  records.length = 0;
}

// Unsampled spans send nothing.
binding.trace_sample_rate[0] = 0;
{
  const span = tracer.startSpan('unsampled', { attributes: { a: 1 } });
  span.setAttribute('b', 2);
  span.addEvent('event');
  span.updateName('renamed');
  span.end();
  tracer[kStartSpan]('unsampled', {
    builtinAttributes: [c.kSpanHttpMethod, 'GET'],
  }).end();
  assert.strictEqual(records.length, 0);
}
