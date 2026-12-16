'use strict';

const common = require('../common');
const assert = require('assert');
const nsolid = require('nsolid');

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
  {
    config: {
      otlp: 'otlp',
      otlpConfig: {
        url: 'http://localhost:9999',
        protocol: 'nothing'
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
        url: 'http://localhost:9999',
        protocol: 'http'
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
        url: 'http://localhost:9999',
        protocol: 'grpc'
      }
    },
    expected: {
      otlp: 'otlp',
      otlpConfig: {
        url: 'http://localhost:9999',
        protocol: 'grpc'
      }
    }
  },
];

function testConfig(config, expected, cb) {
  nsolid.start(config);
  setTimeout(common.mustCall(() => {
    const { otlp, otlpConfig } = expected;
    assert.strictEqual(nsolid.config.otlp, otlp);
    if (otlpConfig) {
      assert.deepStrictEqual(nsolid.config.otlpConfig, otlpConfig);
    } else {
      assert.strictEqual(nsolid.config.otlpConfig, undefined);
    }
    cb();
  }), 10);
}

function runTests(tests, index, cb) {
  const test = tests[index];
  if (test) {
    testConfig(test.config, test.expected, () => {
      runTests(tests, ++index, cb);
    });
  } else {
    cb();
  }
}

runTests(tests, 0, common.mustCall(() => {
  const otlpConfig = { url: 'http://localhost:9998', protocol: 'http' };
  nsolid.start({ otlpConfig });
  assert.strictEqual(nsolid.config.otlp, 'otlp');
  assert.deepStrictEqual(nsolid.config.otlpConfig, otlpConfig);
}));
