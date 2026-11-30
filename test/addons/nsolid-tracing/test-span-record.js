// Flags: --expose-internals --no-warnings
'use strict';

// The SpanStor built from span records matches what the JSON items used to
// build, and malformed records are dropped without affecting other spans.

const common = require('../../common');
const assert = require('assert');

if (process.argv[2] === 'child') {
  const { internalBinding } = require('internal/test/binding');
  const fixtures = require('../../common/fixtures');
  const {
    encodeSpanRecord,
    endRecord,
    startRecord,
  } = require('../../common/nsolid-span-record');
  const binding = internalBinding('nsolid_api');
  const addon = require(`./build/${common.buildType}/binding`);
  const { setupNSolid } = require('./utils');
  const c = binding.nsolid_consts;
  const api = require(require.resolve('@opentelemetry/api',
                                      { paths: [fixtures.fixturesDir] }));
  addon.skipExpectedTracesCheck();
  setupNSolid({ lookup: false }, common.mustCall(() => {
    assert.ok(require('nsolid').otel.register(api));
    const tracer = api.trace.getTracer('span-record');
    const span = tracer.startSpan('otel', {
      kind: api.SpanKind.SERVER,
      attributes: { 'start': 'x', 'deleted': 'y', 'n': 1 },
    });
    span.setAttribute('n', 2.5);
    span.setAttributes({
      'deleted': null,
      'big': 2 ** 60,
      'neg': -3,
      'huge': 1e21,
      'b': true,
      'array': [1, 'a'],
      'object': { x: 1 },
      'unicode': '日本',
      'quote': '"\\\n',
    });
    span.setAttribute('lone', 'a\ud800');
    // JSON.stringify() escapes a nested lone surrogate, which the agents
    // reject: only this attribute is lost.
    span.setAttribute('nested', ['a\ud800']);
    span.updateName('renamed');
    span.setStatus({ code: api.SpanStatusCode.ERROR, message: 'failed' });
    span.addEvent('event', { e: 1 });
    span.end();

    function push(values) {
      const { nums, count, strings } = encodeSpanRecord(values);
      binding.pushSpanRecord(nums, count, strings);
    }

    function valid(low, ...entries) {
      push(startRecord(c, { id: [0, low] }, [c.kSpanRecordName, `valid-${low}`]));
      push(endRecord(c, { id: [0, low] }, ...entries));
    }

    const name = [c.kSpanRecordName, 'malformed'];
    const malformed = [
      // Too short to name a span, or to hold its header.
      [c.kSpanRecordStart, 0],
      startRecord(c, { id: [0, 10] }).slice(0, 8),
      // Invalid header values.
      startRecord(c, { id: [0, 11], type: 3 }, name),
      startRecord(c, { id: [0, 12], kind: 5 }, name),
      startRecord(c, { id: [0, 13], start: NaN }, name),
      startRecord(c, { id: [0, 14], traceId: [-1, 0, 0, 0] }, name),
      startRecord(c, { id: [0, 15], traceId: [1.5, 0, 0, 0] }, name),
      // Invalid entries.
      startRecord(c, { id: [0, 16] }, [99, 'x']),
      startRecord(c, { id: [0, 17] }, [c.kSpanRecordName, 4]),
      startRecord(c, { id: [0, 18] }, [c.kSpanRecordName]),
      startRecord(c, { id: [0, 19] },
                  [c.kSpanRecordBuiltinString, 1000, 'x']),
      startRecord(c, { id: [0, 20] }, [c.kSpanRecordNumber, 'k', NaN]),
      startRecord(c, { id: [0, 21] }, [c.kSpanRecordString, 'k']),
    ];
    for (const record of malformed) {
      push(record);
      push(endRecord(c, { id: [record[1], record[2]] }));
    }
    // Unused strings.
    {
      const { nums, count } = encodeSpanRecord(
        startRecord(c, { id: [0, 22] }, name));
      binding.pushSpanRecord(nums, count, 'malformedextra');
      push(endRecord(c, { id: [0, 22] }));
    }
    // A count past the array, a non-integer span id, and unknown records.
    binding.pushSpanRecord(new Float64Array(new ArrayBuffer(16)), 3, '');
    push([c.kSpanRecordStart, 0.5, 23]);
    push(endRecord(c, { id: [0, 24] }));
    push([99, 0, 25]);

    // Invalid end records drop their span.
    valid(30);
    for (const [low, fields, entry] of [
      [31, { endReason: 9 }],
      [32, { statusCode: 3 }],
      [33, { end: Infinity }],
      [34, {}, [c.kSpanRecordBuiltinNumber, 1000, 1]],
    ]) {
      push(startRecord(c, { id: [0, low] }, name));
      push(endRecord(c, { id: [0, low], ...fields }, entry ?? []));
    }
    // Invalid built-in numbers are skipped.
    valid(35, [c.kSpanRecordBuiltinNumber, c.kSpanHttpStatusCode, -1],
          [c.kSpanRecordBuiltinNumber, c.kSpanDnsPort, 53]);
    setTimeout(common.mustCall(), 200);
  }));
} else {
  const { spawnSync } = require('child_process');
  const child = spawnSync(process.execPath,
                          ['--expose-internals', '--no-warnings', __filename, 'child'],
                          { encoding: 'utf8' });
  assert.strictEqual(child.status, 0, child.stderr);
  const spans = [...child.stderr.matchAll(/got_trace: (\{[\s\S]*?\n\})/g)]
    .map((match) => JSON.parse(match[1]));
  assert.deepStrictEqual(spans.map((span) => span.name).sort(),
                         ['renamed', 'valid-30', 'valid-35']);

  const otel = spans.find((span) => span.name === 'renamed');
  delete otel.attributes['thread.name'];
  assert.deepStrictEqual(otel.attributes, {
    'start': 'x',
    'n': 2.5,
    'big': 2 ** 60,
    'neg': -3,
    'huge': 1e21,
    'b': true,
    'array': [1, 'a'],
    'object': { x: 1 },
    'unicode': '日本',
    'quote': '"\\\n',
    'lone': 'a�',
  });
  assert.deepStrictEqual(otel.status, { code: 2, message: 'failed' });
  assert.strictEqual(otel.events.length, 1);
  assert.strictEqual(otel.events[0].name, 'event');
  assert.deepStrictEqual(otel.events[0].attributes, { e: 1 });
  assert.strictEqual(otel.kind, 1);

  const valid = spans.find((span) => span.name === 'valid-35');
  delete valid.attributes['thread.name'];
  assert.deepStrictEqual(valid.attributes, { 'dns.port': 53 });
}
