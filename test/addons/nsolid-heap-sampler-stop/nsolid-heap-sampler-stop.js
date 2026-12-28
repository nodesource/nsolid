'use strict';

const { buildType, mustCall, skip } = require('../../common');
const assert = require('assert');
const { setTimeout } = require('timers/promises');

if (process.env.NSOLID_COMMAND)
  skip('required to run without the Console');

const binding = require(`./build/${buildType}/binding`);

const completed = [1, 1, 0];
const failed = [0, 0, 1];
const notStarted = [0, 0, 0];

async function check(scenario, first, second = notStarted) {
  binding[scenario]();
  while (!binding.isFinished())
    await setTimeout(1);
  assert.deepStrictEqual(binding.getCallbacks(0), first, scenario);
  assert.deepStrictEqual(binding.getCallbacks(1), second, scenario);
  assert.strictEqual(binding.isV8Sampling(), false, scenario);
}

(async () => {
  await check('stopSyncAfterTimer', completed);
  await check('restartAfterTimer', completed, completed);
  await check('stopSyncBeforeStart', failed);
  await check('stopTwice', completed);
})().then(mustCall());
