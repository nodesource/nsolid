// Flags: --expose-internals --no-warnings --allow-natives-syntax
'use strict';

// Span IDs with the high bit set, and built-in attributes, through both the
// fallback and the fast call.

const common = require('../../common');
const assert = require('assert');
const { internalBinding } = require('internal/test/binding');
const { setupNSolid } = require('./utils');
const { checkTracesOnExit } = require('../../common/nsolid-traces');
const {
  encodeSpanRecord,
  endRecord,
  startRecord,
} = require('../../common/nsolid-span-record');
const addon = require(`./build/${common.buildType}/binding`);
const binding = internalBinding('nsolid_api');
const c = binding.nsolid_consts;
const low = 0xabcdef01;
const highs = [0x92345678, 0x87654321];
const traceIds = ['12345678901234567890123456789012',
                  '87654321876543218765432187654321'];

checkTracesOnExit(addon, highs.map((high, i) => ({
  name: 'span',
  spanId: high.toString(16) + low.toString(16),
  traceId: traceIds[i],
  parentId: '0000000000000000',
  thread_id: 0,
  type: addon.kSpanCustom,
  end_reason: addon.kSpanEndOk,
  attributes: { 'http.url': 'http://localhost/', 'http.status_code': 200 },
})));

setupNSolid({ lookup: false }, common.mustCall(() => {
  function push({ nums, count, strings }) {
    binding.pushSpanRecord(nums, count, strings);
  }

  function span(i) {
    const id = [highs[i], low];
    const traceId = [0, 8, 16, 24].map(
      (offset) => parseInt(traceIds[i].slice(offset, offset + 8), 16));
    const monotonic = performance.now();
    const start = performance.timeOrigin + monotonic;
    push(encodeSpanRecord(startRecord(
      c, { id, traceId, start, monotonic },
      [c.kSpanRecordName, 'span'],
      [c.kSpanRecordBuiltinString, c.kSpanHttpReqUrl, 'http://localhost/'])));
    push(encodeSpanRecord(endRecord(
      c, { id },
      [c.kSpanRecordBuiltinNumber, c.kSpanHttpStatusCode, 200])));
  }

  eval('%PrepareFunctionForOptimization(push)');
  span(0);
  const getCount = common.isDebug ?
    internalBinding('debug').getV8FastApiCallCount : undefined;
  const before = getCount?.('nsolid.pushSpanRecord');
  eval('%OptimizeFunctionOnNextCall(push)');
  span(1);
  if (getCount) {
    assert.ok(getCount('nsolid.pushSpanRecord') >= before + 2);
  }
}));
