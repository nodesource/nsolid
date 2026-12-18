'use strict';

const common = require('../common');
if (common.isWindows)
  common.skip('POSIX signal handlers are required');

const { spawnSyncAndAssert } = require('../common/child_process');
const { dirname, join } = require('path');

spawnSyncAndAssert(
  join(dirname(process.execPath), 'embedtest'),
  [
    '--no-default-signal-handling',
    `for (const signal of ['SIGINT', 'SIGTERM', 'SIGHUP']) {
      const listener = () => {};
      process.on(signal, listener);
      process.removeListener(signal, listener);
    }`,
  ],
  { stdout: '', stderr: '' });
