import assert from 'node:assert/strict'
import { readFileSync } from 'node:fs'
import test from 'node:test'
import { Script } from 'node:vm'
import ts from 'typescript'
import { pathsReady } from '../src/controls.ts'
import { ShaderStats } from '../src/shaderStats.ts'

// Exercise the real launcher handlers with simulated process events and no native process.
const main = ts.createSourceFile('main.ts', readFileSync(new URL('../src/main.ts', import.meta.url), 'utf8'), ts.ScriptTarget.Latest)
const names = ['preparationKey', 'resetLiveMetrics', 'ingestLogMetrics', 'updateShaderDrawer', 'handleProcessStatus',
  'launchProcess', 'matchesShaderRun', 'isBusyProcess', 'applySetupFix']
const handlers = main.statements.filter(node => ts.isFunctionDeclaration(node) && names.includes(node.name?.text))
assert.equal(handlers.length, names.length)
const script = new Script(ts.transpileModule(handlers.map(node => node.getText(main)).join('\n'), {
  compilerOptions: { target: ts.ScriptTarget.ES2022, module: ts.ModuleKind.None },
}).outputText)

async function fixture() {
  const calls = [], result = {}, summary = {}
  const state = {
    ShaderStats, calls, tab: 'Play', process: undefined, setupBusy: null, setupResults: {},
    result, summary, shaderRun: undefined, t: String, getLanguage: () => 'en',
    config: {
      paths: { gameDir: 'F:/first', larpExe: 'F:/first/vodka.exe', cacheDir: 'F:/cache', shaderReplace: '', dataDir: 'F:/data' },
      launch: { prepareMode: 'full' },
    },
    starting: false, stopping: false, modsBusy: false, runtimeBusy: false,
    updateInstalling: false, updateRevision: 0, cacheEdit: undefined,
    pathStates: {
      gameDir: { state: 'ok' }, larpExe: { state: 'ok' }, cacheDir: { state: 'ok' },
      shaderReplace: { state: 'optional' }, dataDir: { state: 'ok' },
    },
    el: id => ({ 'shader-drawer': {}, 'shader-result': result, 'shader-result-text': summary })[id],
    updateChrome() { state.updateShaderDrawer() }, pathsReady,
    setNotice(text) { state.notice = text }, refineFailureNotice: p => ({ text: p.message }), refreshSettings() {}, refreshBindings() {},
    flushPendingWrites: async () => {},
    invoke(command, args) { calls.push([command, args?.kind]) },
    async prepare() {
      await state.launchProcess('shaders')
      assert.deepEqual(calls.pop(), ['start_process', 'shaders'])
      state.status(true)
    },
    status(active, extra) {
      state.handleProcessStatus({ kind: 'shaders', active, message: 'Preparing shaders', ...extra })
    },
  }
  script.runInNewContext(state)
  await state.prepare()
  return state
}

test('shader history follows the prepared inputs, even when changed before completion', async () => {
  for (const [section, key, value] of [
    ['paths', 'gameDir', 'F:/other'], ['paths', 'larpExe', 'F:/other/vodka.exe'],
    ['paths', 'cacheDir', 'G:/new'], ['paths', 'shaderReplace', 'G:/shaders'],
    ['launch', 'prepareMode', 'fast'], ['launch', 'anisotropy', '16'],
  ]) {
    for (const during of [true, false]) {
      const s = await fixture()
      s.ingestLogMetrics({ text: 'prepared 3/3 shaders (2 cached, 1 newly translated, 3 pipelines, 0 skipped)' })
      if (!during) {
        s.status(false)
        assert.equal(s.result.hidden, false)
      }
      s.config[section][key] = value
      if (key === 'shaderReplace') s.pathStates.shaderReplace.state = 'ok'
      if (during) s.status(false, { message: 'Prepare Shaders finished' })
      else s.updateChrome()
      assert.equal(s.result.hidden, true, key)
      assert.equal(s.summary.textContent, '', key)
      assert.equal(s.notice, undefined, key)
      assert.deepEqual(s.calls, [], key)
    }
  }
})

test('invalid cache paths and unresolved cache edits discard the previous result', async () => {
  for (const draft of [true, false]) {
    const s = await fixture()
    s.shaderStats.ingest('PROGRESS 8/8')
    s.status(false)
    if (draft) s.cacheEdit = { value: 'G:/new' }
    else s.pathStates.cacheDir.state = 'error'
    s.updateChrome()
    assert.equal(s.result.hidden, true)
    s.cacheEdit = undefined
    s.pathStates.cacheDir.state = 'ok'
    s.updateChrome()
    assert.equal(s.result.hidden, true)
    await s.prepare()
    s.shaderStats.ingest('PROGRESS 2/2')
    s.status(false)
    assert.equal(s.summary.textContent, 'Last shader preparation · Processed 2 / 2')
  }
})

test('last run survives play-only settings and Play without consuming late logs', async () => {
  const s = await fixture()
  s.config.paths.dataDir = 'G:/saves'
  s.config.launch.perfOverlay = true
  s.ingestLogMetrics({ text: 'prepared 3/3 shaders (2 cached, 1 newly translated, 3 pipelines, 0 skipped)' })
  s.status(false)
  const expected = 'Last shader preparation · Processed 3 / 3 · Cached 2 · Newly translated 1 · Pipelines 3 · Skipped 0'
  assert.equal(s.summary.textContent, expected)
  s.ingestLogMetrics({ text: 'PROGRESS 99/99' })
  s.status(true, { kind: 'play' })
  assert.equal(s.result.hidden, true)
  s.status(false, { kind: 'play' })
  assert.equal(s.result.hidden, false)
  assert.equal(s.summary.textContent, expected)
  assert.deepEqual(s.calls, [])
})

test('an interrupted run stays incomplete even after a duplicate terminal event', async () => {
  const s = await fixture()
  s.shaderStats.ingest('PROGRESS 8/8')
  s.status(false, { cancelled: true })
  s.status(false)
  assert.equal(s.summary.textContent, 'Shader preparation incomplete · Processed 8 / 8')
})

test('repairing shader replacements invalidates the report and failed launches cannot restore it', async () => {
  const s = await fixture()
  s.shaderStats.ingest('PROGRESS 8/8')
  s.status(false)
  assert.equal(s.result.hidden, false)
  assert.equal(await s.applySetupFix('shaders'), true)
  s.updateChrome()
  assert.equal(s.result.hidden, true)
  s.invoke = async () => { throw new Error('startup failed') }
  await s.launchProcess('shaders')
  assert.equal(s.shaderRun, undefined)
  assert.equal(s.notice.message, 'startup failed')
})

test('a failed preparation still reports the error and keeps partial counts', async () => {
  const s = await fixture()
  s.shaderStats.ingest('PROGRESS 2/8')
  s.status(false, { failed: true, message: 'compiler failure' })
  assert.equal(s.notice, 'compiler failure')
  assert.equal(s.summary.textContent, 'Shader preparation incomplete · Processed 2 / 8')
})
