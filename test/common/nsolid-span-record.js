'use strict';

// Builds and reads the span records that lib/internal/otel/trace.js sends to
// the nsolid_api binding. See NSOLID_SPAN_RECORD_TAGS in
// src/nsolid/nsolid_trace.h for the layout.

const assert = require('assert');

// `values` are the record's numbers in order. A string stands for its length,
// and its text is appended to the record's strings.
function encodeSpanRecord(values) {
  const nums = new Float64Array(new ArrayBuffer(Math.max(values.length, 1) * 8));
  const strings = [];
  values.forEach((value, i) => {
    if (typeof value === 'string') {
      nums[i] = value.length;
      strings.push(value);
    } else {
      nums[i] = value;
    }
  });
  return { nums, count: values.length, strings: strings.join('') };
}

// The numbers of a start record, followed by `entries`.
function startRecord(consts, {
  id,
  traceId = [0x11111111, 0x11111111, 0x11111111, 0x11111111],
  parentId = [0, 0],
  start = performance.timeOrigin + performance.now(),
  monotonic = NaN,
  type = consts.kSpanCustom,
  kind = 0,
}, ...entries) {
  return [consts.kSpanRecordStart, ...id, ...traceId, ...parentId,
          start, monotonic, type, kind, ...entries.flat()];
}

// The numbers of an end record, followed by `entries`.
function endRecord(consts, {
  id,
  end = performance.timeOrigin + performance.now(),
  endReason = consts.kSpanEndOk,
  statusCode = 0,
}, ...entries) {
  return [consts.kSpanRecordEnd, ...id, end, endReason, statusCode,
          ...entries.flat()];
}

function decodeSpanRecord(consts, nums, count, strings) {
  let pos = 0;
  let offset = 0;
  const num = () => {
    assert.ok(pos < count);
    return nums[pos++];
  };
  const str = () => {
    const length = num();
    const value = strings.slice(offset, offset + length);
    offset += length;
    return value;
  };

  const record = { tag: num(), spanId: [num(), num()], entries: [] };
  if (record.tag === consts.kSpanRecordStart) {
    record.traceId = [num(), num(), num(), num()];
    record.parentId = [num(), num()];
    record.start = num();
    record.monotonic = num();
    record.type = num();
    record.kind = num();
  } else {
    assert.strictEqual(record.tag, consts.kSpanRecordEnd);
    record.end = num();
    record.endReason = num();
    record.statusCode = num();
  }

  while (pos < count) {
    const tag = num();
    switch (tag) {
      case consts.kSpanRecordBool:
        record.entries.push({ tag, key: str(), value: num() === 1 });
        break;
      case consts.kSpanRecordNumber:
        record.entries.push({ tag, key: str(), value: num() });
        break;
      case consts.kSpanRecordString:
      case consts.kSpanRecordJson:
        record.entries.push({ tag, key: str(), value: str() });
        break;
      case consts.kSpanRecordDelete:
        record.entries.push({ tag, key: str() });
        break;
      case consts.kSpanRecordBuiltinNumber:
        record.entries.push({ tag, type: num(), value: num() });
        break;
      case consts.kSpanRecordBuiltinString:
        record.entries.push({ tag, type: num(), value: str() });
        break;
      default:
        record.entries.push({ tag, value: str() });
    }
  }

  assert.strictEqual(offset, strings.length);
  return record;
}

module.exports = {
  decodeSpanRecord,
  encodeSpanRecord,
  endRecord,
  startRecord,
};
