// Regression tests for scripts/build_openapi.js: each one changes a copy of the sources and checks
// that the generator notices. Run with `npm run openapi:test`.

import assert from 'node:assert/strict';
import { spawnSync } from 'node:child_process';
import { cpSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { dirname, join } from 'node:path';
import { after, before, beforeEach, test } from 'node:test';
import { fileURLToPath } from 'node:url';

const ROOT = join(dirname(fileURLToPath(import.meta.url)), '..', '..');
const JSON_PARSER = 'src/server/api/json_parameters_parser.cpp';
const NEAREST_GRAMMAR = 'include/server/api/nearest_parameter_grammar.hpp';
const DESCRIPTIONS = 'docs/openapi/descriptions.yaml';
const COPIED = ['include/server', 'include/engine', 'src/server', 'src/tools', 'docs/openapi', 'docs/openapi.yaml', 'unit_tests/fixtures/openapi_parameter_cases.json'];

let tree;

before(() => {
  tree = mkdtempSync(join(tmpdir(), 'osrm-openapi-'));
});
beforeEach(() => {
  for (const path of COPIED) cpSync(join(ROOT, path), join(tree, path), { recursive: true });
});
after(() => rmSync(tree, { recursive: true, force: true }));

function replace(file, from, to) {
  const path = join(tree, file);
  const text = readFileSync(path, 'utf8');
  assert.equal(text.split(from).length, 2, `expected exactly one match in ${file}: ${from}`);
  writeFileSync(path, text.replace(from, () => to));
}

function generate(...args) {
  const { status, stderr } = spawnSync(process.execPath, [join(ROOT, 'scripts/build_openapi.js'), `--root=${tree}`, ...args], { encoding: 'utf8' });
  return { status, stderr };
}

function assertFails(pattern) {
  const { status, stderr } = generate('--check');
  assert.match(stderr, pattern);
  assert.equal(status, 1);
}

// Adds code to the POST parser of the nearest service.
const NEAREST_POST = '    // number: how many results to return per coordinate\n';
const addToNearestPost = (code) => replace(JSON_PARSER, NEAREST_POST, `${code}\n${NEAREST_POST}`);

test('the committed files are up to date', () => {
  const { status, stderr } = generate('--check');
  assert.equal(status, 0, stderr);
});

test('a JSON option read with HasMember and a subscript is reported', () => {
  addToNearestPost('if (doc.HasMember("result_count")) params.number_of_results = doc["result_count"].GetUint();');
  assertFails(/json_parameters_parser\.cpp:\d+: unsupported JSON access HasMember\(\)/);
});

test('a JSON option read with only a subscript is reported', () => {
  addToNearestPost('params.number_of_results = doc["result_count"].GetUint();');
  assertFails(/unsupported JSON access doc\["result_count"\]/);
});

test('a JSON option with a computed name is reported', () => {
  addToNearestPost('if (const auto it = doc.FindMember(name); it != doc.MemberEnd()) params.number_of_results = it->value.GetUint();');
  assertFails(/unsupported JSON access FindMember\(name\)/);
});

test('iterating over the members of the JSON body is reported', () => {
  addToNearestPost('for (const auto &m : doc.GetObject()) params.number_of_results = m.value.GetUint();');
  assertFails(/unsupported JSON access GetObject\(\)/);
});

test('a new JSON option read with FindMember needs a description', () => {
  addToNearestPost('if (const auto it = doc.FindMember("result_count"); it != doc.MemberEnd()) { if (!it->value.IsUint()) return failOpt(error, ""); }');
  assertFails(/parameter 'result_count' \(nearest\) has no description/);
});

test('a new JSON option read in a new helper needs a description', () => {
  replace(
    JSON_PARSER,
    'bool parseIndexArray(',
    `bool parseExtra(const rj::Value &doc, std::string &error)
{
    if (const auto it = doc.FindMember("result_count"); it != doc.MemberEnd()) { if (!it->value.IsUint()) return fail(error, ""); }
    return true;
}

bool parseIndexArray(`,
  );
  addToNearestPost('if (!parseExtra(doc, error)) return std::nullopt;');
  assertFails(/parameter 'result_count' \(nearest\) has no description/);
});

test('a new URL option needs a description', () => {
  replace(NEAREST_GRAMMAR, '(number_rule | ', '((x3::lit("result_count=") > x3::uint_) | number_rule | ');
  assertFails(/parameter 'result_count' \(nearest\) has no description/);
});

test('a stale constraint is reported', () => {
  replace(DESCRIPTIONS, '{parameter: number, minimum: 1}', '{parameter: result_count, minimum: 1}');
  assertFails(/constraint on unknown parameter 'result_count'/);
});

test('a documented default is compared with the omitted option by the unit test', () => {
  replace(DESCRIPTIONS, 'Must be at least 1.\n    default: 1', 'Must be at least 1.\n    default: 2');
  assert.equal(generate().status, 0);
  const { cases } = JSON.parse(readFileSync(join(tree, 'unit_tests/fixtures/openapi_parameter_cases.json'), 'utf8'));
  const defaults = cases.filter((c) => c.service === 'nearest' && c.parameter === 'number' && c.expect === 'default');
  assert.deepEqual(defaults.map((c) => c.method), ['get', 'post']);
  assert.ok(defaults[0].input.endsWith('?number=2') && !defaults[0].omitted.includes('number'));
  assert.equal(JSON.parse(defaults[1].input).number, 2);
  assert.ok(!('number' in JSON.parse(defaults[1].omitted)));
});
