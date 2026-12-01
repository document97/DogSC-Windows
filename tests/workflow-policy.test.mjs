import {test} from 'node:test';
import assert from 'node:assert/strict';
import {isReadmeOnly} from '../scripts/classify-changes.mjs';
import {mergeGatePasses} from '../scripts/merge-gate.mjs';
test('README-only PR receives exemption, including translated README documents', () => {
  assert.equal(isReadmeOnly(['README.md', 'docs/README.zh-CN.md']), true);
  assert.equal(isReadmeOnly(['README']), true);
});
test('a code change mixed with README must run build and tests', () => {
  assert.equal(isReadmeOnly(['README.md', 'src/core/Timeline.cpp']), false);
});
test('workflows, licenses, other docs and scripts cannot use the exemption', () => {
  for (const path of ['LICENSE', '.github/workflows/pr-validation.yml', 'docs/PORTING.md', 'README.mjs', 'README.md/run.ps1', 'src/notREADME.md'])
    assert.equal(isReadmeOnly([path]), false, path);
});
test('empty, malformed and truncated input never grants an exemption', () => {
  for (const paths of [[], null, undefined, ['README.md', null], {}]) assert.equal(isReadmeOnly(paths), false);
});
test('README exemption requires successful change enumeration and policy checks', () => {
  assert.equal(mergeGatePasses('success', 'true', 'skipped'), true);
  for (const state of ['failure', 'cancelled', 'skipped', undefined])
    assert.equal(mergeGatePasses(state, 'true', 'success'), false);
});
test('code changes cannot pass with failed, cancelled, missing or skipped Windows validation', () => {
  assert.equal(mergeGatePasses('success', 'false', 'success'), true);
  for (const state of ['failure', 'cancelled', 'skipped', undefined])
    assert.equal(mergeGatePasses('success', 'false', state), false);
});
