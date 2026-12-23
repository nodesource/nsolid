'use strict';

const common = require('../common');
const assert = require('assert');
const nsolid = require('nsolid');
const { spawn } = require('child_process');


const tests = [
  {
    config: {
      otlp: 'rubbish'
    },
    expected: {
      otlp: undefined,
      otlpConfig: undefined
    }
  },
  {
    config: {
      otlp: 'otlp'
    },
    expected: {
      otlp: 'otlp',
      otlpConfig: undefined
    }
  },
  {
    config: {
      otlp: 'otlp',
      otlpConfig: {
        url: 'http://localhost:9999',
        whatever: 'nothing'
      }
    },
    expected: {
      otlp: 'otlp',
      otlpConfig: {
        url: 'http://localhost:9999',
        protocol: 'http'
      }
    }
  },
  {
    config: {
      otlp: 'otlp',
      otlpConfig: {
        whatever: 'nothing'
      }
    },
    expected: {
      otlp: undefined,
      otlpConfig: undefined
    }
  },
  {
    config: {
      otlp: 'otlp',
      otlpConfig: {
        url: 1234
      }
    },
    expected: {
      otlp: undefined,
      otlpConfig: undefined
    }
  },
];

if (process.argv[2] === 'child') {
  nsolid.start();
  const test = tests[process.argv[3]];
  const { expected } = test;
  const { otlp, otlpConfig } = expected;
  assert.strictEqual(nsolid.config.otlp, otlp);
  if (otlpConfig) {
    assert.deepStrictEqual(nsolid.config.otlpConfig, otlpConfig);
  } else {
    assert.strictEqual(nsolid.config.otlpConfig, undefined);
  }
} else {
  for (let i = 0; i < tests.length; ++i) {
    const config = tests[i].config;
    const env = {
      NSOLID_OTLP: config.otlp
    };

    if (typeof config.otlpConfig === 'string') {
      env.NSOLID_OTLP_CONFIG = config.otlpConfig;
    } else {
      env.NSOLID_OTLP_CONFIG = JSON.stringify(config.otlpConfig);
    }

    const cp = spawn(process.execPath, [ __filename, 'child', i ], { env });
    cp.on('exit', common.mustCall((code, signal) => {
      assert.strictEqual(code, 0);
      assert.strictEqual(signal, null);
    }));
  }
}
