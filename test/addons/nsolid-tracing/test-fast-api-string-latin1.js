// Flags: --expose-internals --no-warnings --allow-natives-syntax
'use strict';

// Latin-1 record strings go through the fast call. Two-byte ones take the
// fallback, which also replaces lone surrogates, like node::Utf8Value.

const common = require('../../common');
const assert = require('assert');
const { internalBinding } = require('internal/test/binding');
const { checkTracesOnExit } = require('../../common/nsolid-traces');
const {
  encodeSpanRecord,
  endRecord,
  startRecord,
} = require('../../common/nsolid-span-record');
const { setupNSolid } = require('./utils');
const addon = require(`./build/${common.buildType}/binding`);

const binding = internalBinding('nsolid_api');
const c = binding.nsolid_consts;

const expectedTraces = [
  {
    attributes: {
      'http.url': 'http://localhost/mañana',
    },
    end_reason: addon.kSpanEndOk,
    name: 'España',
    parentId: '0000000000000000',
    spanId: '0000000000000001',
    kind: addon.kClient,
    type: addon.kSpanCustom,
  },
  {
    attributes: {
      'http.url': 'http://localhost/��',
    },
    end_reason: addon.kSpanEndOk,
    name: 'España 日本 😀',
    parentId: '0000000000000000',
    spanId: '0000000000000002',
    kind: addon.kClient,
    type: addon.kSpanCustom,
  },
];

checkTracesOnExit(addon, expectedTraces);

setupNSolid({ lookup: false }, common.mustCall(() => {
  function push({ nums, count, strings }) {
    binding.pushSpanRecord(nums, count, strings);
  }

  function start(id, name, url) {
    const fields = { id, traceId: [0, 0, 0, id[1]], kind: addon.kClient };
    push(encodeSpanRecord(startRecord(
      c, fields,
      [c.kSpanRecordName, name],
      [c.kSpanRecordBuiltinString, c.kSpanHttpReqUrl, url])));
  }

  const getCount = common.isDebug ?
    internalBinding('debug').getV8FastApiCallCount : () => 0;
  eval('%PrepareFunctionForOptimization(push)');
  eval('%OptimizeFunctionOnNextCall(push)');
  const before = getCount('nsolid.pushSpanRecord');
  start([0, 1], 'Espa\u00f1a', 'http://localhost/ma\u00f1ana');
  if (common.isDebug) {
    assert.strictEqual(getCount('nsolid.pushSpanRecord'), before + 1);
  }
  // A low surrogate before a high one is two lone surrogates.
  start([0, 2], 'Espa\u00f1a \u65e5\u672c \ud83d\ude00',
        'http://localhost/\udc00\ud800');
  if (common.isDebug) {
    assert.strictEqual(getCount('nsolid.pushSpanRecord'), before + 1);
  }
  push(encodeSpanRecord(endRecord(c, { id: [0, 1] })));
  push(encodeSpanRecord(endRecord(c, { id: [0, 2] })));

  setTimeout(() => {}, 100);
}));
