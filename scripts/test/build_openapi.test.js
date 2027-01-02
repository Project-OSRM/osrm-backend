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
const NEAREST_PARAMETERS = 'include/engine/api/nearest_parameters.hpp';
const DESCRIPTIONS = 'docs/openapi/descriptions.yaml';
const COPIED = ['include/server', 'include/engine', 'src/server', 'src/engine', 'src/tools', 'src/util/coordinate.cpp', 'src/nodejs/node_osrm.cpp', 'src/python/src/osrm_nb.cpp', 'src/python/osrm/osrm_ext.pyi', 'docs/http.md', 'docs/openapi', 'docs/openapi.yaml', 'unit_tests/fixtures/openapi_parameter_cases.json'];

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

for (const call of ['doc.FindMember ("result_count")', 'doc.FindMember( "result_count" )', 'doc\n.FindMember\n(\n"result_count"\n)']) {
  test(`a new JSON option read with ${JSON.stringify(call)} needs a description`, () => {
    addToNearestPost(`if (const auto it = ${call}; it != doc.MemberEnd()) { if (!it->value.IsUint()) return failOpt(error, ""); }`);
    assertFails(/parameter 'result_count' \(nearest\) has no description/);
  });
}

test('spaces in the JSON parser do not change the spec', () => {
  const path = join(tree, JSON_PARSER);
  const spaced = readFileSync(path, 'utf8').replace(/"(?:\\.|[^"\\])*"|\.(?=\D)|->|::|\((?=\S)/g, (m) => (m.startsWith('"') ? m : ` ${m} `));
  assert.match(spaced, /FindMember \(/);
  writeFileSync(path, spaced);
  const { status, stderr } = generate('--check');
  assert.equal(status, 0, stderr);
});

test('a reported line number counts calls that span several lines', () => {
  addToNearestPost('const auto it = doc\n.FindMember\n(\n"number"\n);\ndoc.HasMember("result_count");');
  const line = readFileSync(join(tree, JSON_PARSER), 'utf8').split('\n').findIndex((l) => l.startsWith('doc.HasMember')) + 1;
  assertFails(new RegExp(`json_parameters_parser\\.cpp:${line}: unsupported JSON access HasMember`));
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

test('a changed bound in IsValid() changes the spec', () => {
  replace('include/engine/bearing.hpp', 'range <= 180', 'range <= 90');
  assertFails(/docs\/openapi\.yaml is out of date/);
  assert.equal(generate().status, 0);
  const spec = readFileSync(join(tree, 'docs/openapi.yaml'), 'utf8');
  assert.match(spec, /minimum: 0\n\s+maximum: 90\n/);
  assert.match(spec, /`range` in 0\.\.90;/);
});

test('a new rule in IsValid() that is not understood is reported', () => {
  replace(NEAREST_PARAMETERS, 'number_of_results >= 1', 'number_of_results >= 1 && number_of_results % 2 == 0');
  assertFails(/nearest_parameters\.hpp: IsValid\(\) rule not understood: number_of_results % 2 == 0/);
});

test('a changed constant changes the text', () => {
  replace('include/engine/routing_algorithms/map_matching.hpp', 'DEFAULT_GPS_PRECISION = 5', 'DEFAULT_GPS_PRECISION = 6');
  assert.equal(generate().status, 0);
  assert.match(readFileSync(join(tree, 'docs/openapi.yaml'), 'utf8'), /18 m \(a precision of 6 m\)/);
});

test('a changed constant is reported in every document that repeats it', () => {
  replace('include/engine/trip/trip_noon_bean.hpp', 'DP_MAX_FEASIBLE = 15', 'DP_MAX_FEASIBLE = 12');
  replace('src/engine/routing_algorithms/map_matching.cpp', 'MAX_BROKEN_STATES = 10', 'MAX_BROKEN_STATES = 8');
  const { status, stderr } = generate('--check');
  assert.equal(status, 1);
  for (const file of ['docs/http.md', 'src/nodejs/node_osrm.cpp', 'src/python/src/osrm_nb.cpp', 'src/python/osrm/osrm_ext.pyi']) {
    assert.ok(stderr.includes(`${file}: "15 waypoints" is out of date, DP_MAX_FEASIBLE is 12`), `${file}\n${stderr}`);
  }
  for (const file of ['docs/http.md', 'src/nodejs/node_osrm.cpp']) {
    assert.ok(stderr.includes(`${file}: "10 times the median time between points" is out of date, MAX_BROKEN_STATES is 8`), stderr);
  }
});

test('a number of waypoints in an unrelated sentence is not compared', () => {
  writeFileSync(join(tree, 'docs/http.md'), `${readFileSync(join(tree, 'docs/http.md'), 'utf8')}\nA request with 3 waypoints returns two legs.\n`);
  const { status, stderr } = generate('--check');
  assert.equal(status, 0, stderr);
});

test('an error code in a literal JSON body is found', () => {
  replace('include/server/request_handler.hpp', '\\"InternalError\\"', '\\"RenamedError\\"');
  assert.equal(generate().status, 0);
  assert.match(readFileSync(join(tree, 'docs/openapi.yaml'), 'utf8'), /Error code, one of .*`RenamedError`/);
});

test('a second add() statement of a symbol table is reported', () => {
  replace('include/server/api/base_parameters_grammar.hpp', '"opposite", engine::Approach::OPPOSITE);', '"opposite", engine::Approach::OPPOSITE);\n    sym.add("left", engine::Approach::CURB);');
  assertFails(/symbol table with more than one \.add\(\) statement/);
});

test('a JSON value compared without GetString() is reported', () => {
  addToNearestPost('if (const auto it = doc.FindMember("snapping"); it != doc.MemberEnd() && it->value == "some") params.number_of_results = 1;');
  assertFails(/unsupported JSON access comparison/);
});

test('a server option with a computed help text is reported', () => {
  replace('src/tools/routed.cpp', '("max-trip-size",', '("max-new-size", value<int>(&config.max_locations_trip), help.c_str()) //\n        ("max-trip-size",');
  assertFails(/cannot read the option --max-new-size/);
});

test('an unknown argument does not write files', () => {
  replace('include/engine/bearing.hpp', 'range <= 180', 'range <= 90');
  const before = readFileSync(join(tree, 'docs/openapi.yaml'), 'utf8');
  const { status, stderr } = generate('--chekc');
  assert.equal(status, 1);
  assert.match(stderr, /unknown argument --chekc/);
  assert.equal(readFileSync(join(tree, 'docs/openapi.yaml'), 'utf8'), before);
});

test('the file names added by the commit hook are accepted', () => {
  const { status, stderr } = generate('--check', join(tree, 'docs/openapi.yaml'));
  assert.equal(status, 0, stderr);
});

for (const [what, file, from, to, message] of [
  ['a comparison with !=', JSON_PARSER, 'if (v == "split")', 'if (v != "split")', /unsupported JSON access check "!= "/],
  ['a comparison with a constant', JSON_PARSER, 'value == "any"', 'value == ANY_NAME', /unsupported JSON access check "value == ANY_NAME"/],
  ['a limit in the JSON parser', JSON_PARSER, 'if (!e.IsString())', 'if (!e.IsString() || it->value.Size() > 8)', /unsupported JSON access check "\.Size\(\) >"/],
  ['a refused JSON type', JSON_PARSER, 'params.tidy = it->value.GetBool();', 'if (it->value.IsNull()) return failOpt(error, ""); params.tidy = it->value.GetBool();', /unsupported JSON access check "if/],
  ['a check of an alias', JSON_PARSER, 'params.tidy = it->value.GetBool();', 'const auto &alias = it->value; if (!alias.IsBool()) return failOpt(error, ""); params.tidy = it->value.GetBool();', /alias\.IsBool\(\) checks a value the generator does not follow/],
  ['a constant as key of a symbol table', 'include/server/api/base_parameters_grammar.hpp', '("curb", engine::Approach::CURB)', '(CURB_NAME, engine::Approach::CURB)', /symbol table with a key that is not a string literal/],
  ['an unknown number parser', 'include/server/api/route_parameters_grammar.hpp', 'x3::uint_parser<std::size_t>', 'x3::uint_parser<std::size_t, 16>', /unknown range or format of x3::uint_parser<std::size_t, 16>/],
  ['a computed default of a limit', 'src/tools/routed.cpp', 'max_locations_viaroute)->default_value(500)', 'max_locations_viaroute)->default_value(DEFAULT_SIZE)', /the default of --max-viaroute-size is not a literal/],
  ['an unregistered service', 'src/server/service_handler.cpp', 'service_map["trip"] = ', 'service_map[TRIP] = ', /cannot find the registration of TripService/],
  ['an unread JSON parser call', 'src/server/service/nearest_service.cpp', 'parseJSONParameters<engine::api::NearestParameters>', 'parseJSONParameters<osrm::engine::api::NearestParameters>', /NearestService has a JSON parser, but no call/],
  ['an unknown key', DESCRIPTIONS, 'default: {get: all}\n    example: {get: "1"', 'default: {gett: all}\n    example: {get: "1"', /unknown key 'gett' in destinations\.default/],
  ['a missing tile description', DESCRIPTIONS, '  z: Zoom level.', '  zoom: Zoom level.', /tile\.z has no description/],
  ['an unknown option in an example', DESCRIPTIONS, '13.428555,52.523219?overview=false', '13.428555,52.523219?overvieww=false', /the example of 'route' uses the unknown option 'overvieww'/],
]) {
  test(`${what} is reported`, () => {
    replace(file, from, to);
    assertFails(message);
  });
}

test('an example without options is accepted', () => {
  replace(DESCRIPTIONS, '13.428555,52.523219?overview=false', '13.428555,52.523219');
  const { status, stderr } = generate();
  assert.equal(status, 0, stderr);
});

test('a JSON option read through nested helpers needs a description', () => {
  const helper = (name, body) => `bool ${name}(const rj::Value &doc, std::string &error)\n{\n${body}\n    return true;\n}\n\n`;
  replace(JSON_PARSER, 'bool parseIndexArray(', `${helper('parseInner', '    if (const auto it = doc.FindMember("result_count"); it != doc.MemberEnd()) { if (!it->value.IsUint()) return fail(error, ""); }')}${helper('parseOuter', '    if (!parseInner(doc, error)) return false;')}bool parseIndexArray(`);
  addToNearestPost('if (!parseOuter(doc, error)) return std::nullopt;');
  assertFails(/parameter 'result_count' \(nearest\) has no description/);
});

test('a JSON helper from another file is reported', () => {
  addToNearestPost('params.number_of_results = util::json::readUint(doc, "result_count");');
  assertFails(/util::json::readUint\(\) gets the JSON body but is not defined in this file/);
});

test('a space inside a literal is kept', () => {
  replace(JSON_PARSER, 'poly6_prefix = "polyline6("', 'poly6_prefix = "LINESTRING ("');
  assert.equal(generate().status, 0);
  assert.match(readFileSync(join(tree, 'docs/openapi.yaml'), 'utf8'), /LINESTRING \\\(/);
});

test('a switch without a documented default is reported', () => {
  replace(DESCRIPTIONS, '    default: false\n    example: {get: "true", post: true}\n  tidy:', '    example: {get: "true", post: true}\n  tidy:');
  assertFails(/route\.steps \(get\) needs a default/);
});

test('a documented default is compared with the omitted option by the unit test', () => {
  replace(DESCRIPTIONS, 'for each coordinate.\n    default: 1', 'for each coordinate.\n    default: 2');
  assert.equal(generate().status, 0);
  const { cases } = JSON.parse(readFileSync(join(tree, 'unit_tests/fixtures/openapi_parameter_cases.json'), 'utf8'));
  const defaults = cases.filter((c) => c.service === 'nearest' && c.parameter === 'number' && c.expect === 'default');
  assert.deepEqual(defaults.map((c) => c.method), ['get', 'post']);
  assert.ok(defaults[0].input.endsWith('?number=2') && !defaults[0].omitted.includes('number'));
  assert.equal(JSON.parse(defaults[1].input).number, 2);
  assert.ok(!('number' in JSON.parse(defaults[1].omitted)));
});
