// Flags: --expose-internals --no-warnings --allow-natives-syntax
'use strict';

// Start records carry the span, trace and parent IDs as uint32 words. Check
// that C++ hex-encodes them (zero-padded, high word first) into the SpanStor,
// through both the fallback and the fast call.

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

const traceWords = [0x00000001, 0x0000abcd, 0xffffffff, 0x80000000];
const traceId = '000000010000abcdffffffff80000000';
const root = [0x00000001, 0x00000002];
const child = [0x92345678, 0xabcdef01];

checkTracesOnExit(addon, [{
  name: 'root',
  spanId: '0000000100000002',
  traceId,
  parentId: '0000000000000000',
  type: addon.kSpanCustom,
  end_reason: addon.kSpanEndOk,
  children: [{
    name: 'child',
    spanId: '92345678abcdef01',
    traceId,
    parentId: '0000000100000002',
    type: addon.kSpanCustom,
    end_reason: addon.kSpanEndOk,
  }],
}]);

setupNSolid({ lookup: false }, common.mustCall(() => {
  function push({ nums, count, strings }) {
    binding.pushSpanRecord(nums, count, strings);
  }

  function start(name, id, parentId) {
    const monotonic = performance.now();
    push(encodeSpanRecord(startRecord(c, {
      id,
      traceId: traceWords,
      parentId,
      start: performance.timeOrigin + monotonic,
      monotonic,
    }, [c.kSpanRecordName, name])));
  }

  const getCount = common.isDebug ?
    internalBinding('debug').getV8FastApiCallCount : undefined;
  eval('%PrepareFunctionForOptimization(push)');
  start('root', root, [0, 0]);
  const before = getCount?.('nsolid.pushSpanRecord');
  eval('%OptimizeFunctionOnNextCall(push)');
  start('child', child, root);
  if (getCount) {
    assert.strictEqual(getCount('nsolid.pushSpanRecord'), before + 1);
  }

  for (const id of [child, root]) {
    push(encodeSpanRecord(endRecord(c, { id })));
  }
}));
