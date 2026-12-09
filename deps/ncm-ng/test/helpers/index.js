'use strict'

const fs = require('node:fs')
const os = require('node:os')
const path = require('node:path')
const Module = require('node:module')
const assert = require('node:assert/strict')

exports.fixture = function (t, files = {}) {
  const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'ncm-ng-test-'))
  t.after(() => fs.rmSync(dir, { recursive: true, force: true }))
  for (const [name, content] of Object.entries(files)) {
    const file = path.join(dir, name)
    fs.mkdirSync(path.dirname(file), { recursive: true })
    fs.writeFileSync(file, content)
  }
  return dir
}

exports.runWorker = async function (name, input, config, params) {
  let { worker } = require('../../workers/' + name)
  if (params) worker = worker.clone({ parameters: params })
  const result = await worker.run({ worker, cancel () {} }, input, config)
  assert.ifError(result.error)
  return result.output
}

// Load one CommonJS module with explicit boundary doubles, without changing
// require.cache or patching dependency loading for other tests.
exports.load = function (file, mocks = {}) {
  const filename = path.resolve(__dirname, '../..', file)
  const instance = new Module(filename, module)
  instance.filename = filename
  instance.paths = Module._nodeModulePaths(path.dirname(filename))
  const originalRequire = instance.require.bind(instance)
  instance.require = name => Object.hasOwn(mocks, name) ? mocks[name] : originalRequire(name)
  instance._compile(fs.readFileSync(filename, 'utf8'), filename)
  return instance.exports
}
