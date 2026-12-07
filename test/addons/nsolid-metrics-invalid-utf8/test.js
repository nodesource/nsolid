'use strict';

const common = require('../../common');
if (common.isWindows)
  common.skip('Windows process titles require valid UTF-8');
if (common.isSunOS || common.isIBMi)
  common.skip(`Setting process titles is unsupported on ${process.platform}`);

const assert = require('assert');
const binding = require(`./build/${common.buildType}/binding`);
const title = process.title;

for (const input of [
  Buffer.from('valid-\u00e9-\ud83d\ude00-"\\\n'),
  Buffer.from([0x61, 0xff, 0x62]),
  Buffer.from([0x61, 0xc3, 0x28]),
  Buffer.from([0x61, 0xe2, 0x82]),
]) {
  const metrics = JSON.parse(binding.metrics(input));
  assert.strictEqual(metrics.title, input.toString('utf8'));
  assert.strictEqual(typeof metrics.user, 'string');
  assert.strictEqual(typeof metrics.timestamp, 'number');
  assert.strictEqual(process.title, title);
}
