#!/usr/bin/env node
// Generates docs/openapi.yaml (OpenAPI 3.1) for the osrm-routed HTTP API from the C++ sources.
//
// What comes from the code:
//   - services, versions and the parameter type each service parses (src/server/service_handler.cpp,
//     src/server/service/*.cpp, include/server/service/*.hpp, src/server/api/parameters_parser.cpp)
//   - GET query options, their accepted values and patterns, by compiling the Boost.Spirit X3
//     grammars in include/server/api/*_grammar.hpp (starting at each service's root_rule)
//   - JSON POST keys and accepted value shapes (src/server/api/json_parameters_parser.cpp)
//   - server limits and their defaults (src/tools/routed.cpp, program_options default_value)
//   - the zoom levels of the tile service (include/engine/api/tile_parameters.hpp)
//   - bounds and lengths that are checked after parsing (IsValid() in include/engine/api/*_parameters.hpp,
//     include/engine/bearing.hpp and src/util/coordinate.cpp)
//   - error codes (src/server, src/engine) and constants named in the text as {{NAME}}
// What comes from docs/openapi/descriptions.yaml: prose, examples, defaults and which limit applies where.
//
// It also writes unit_tests/fixtures/openapi_parameter_cases.json, which the server-tests use to check
// the documented values, defaults and bounds against the real parsers and their validation.
//
// Usage:
//   node scripts/build_openapi.js           write the generated files
//   node scripts/build_openapi.js --check   fail if the committed files are out of date
//   --root=DIR                              read and write another source tree (used by the tests)
// Both modes fail when a parameter has no description or the descriptions file has stale entries.

import { readFileSync, writeFileSync, readdirSync } from 'fs';
import { dirname, join, relative } from 'path';
import { fileURLToPath } from 'url';
import YAML from 'yaml';

const ROOT =
  process.argv.find((a) => a.startsWith('--root='))?.slice('--root='.length) || join(dirname(fileURLToPath(import.meta.url)), '..');
const SPEC_FILE = 'docs/openapi.yaml';
const DESCRIPTIONS_FILE = 'docs/openapi/descriptions.yaml';
const CASES_FILE = 'unit_tests/fixtures/openapi_parameter_cases.json';
const UNDOCUMENTED_VALUE = 'zzz_undocumented';

const errors = [];
const fail = (message) => errors.push(message);

const read = (file) => readFileSync(join(ROOT, file), 'utf8');

class ExtractionError extends Error {}
const die = (message) => {
  throw new ExtractionError(message);
};

// ---------------------------------------------------------------------------------------------
// C++ lexical helpers
// ---------------------------------------------------------------------------------------------

// Removes comments, keeping string and character literals (and line structure) intact.
function stripComments(src) {
  let out = '';
  for (let i = 0; i < src.length; ) {
    const c = src[i];
    if (c === '"' || c === '\'') {
      const end = skipLiteral(src, i);
      out += src.slice(i, end);
      i = end;
    } else if (src.startsWith('//', i)) {
      while (i < src.length && src[i] !== '\n') i++;
    } else if (src.startsWith('/*', i)) {
      const end = src.indexOf('*/', i + 2);
      out += src.slice(i, end + 2).replace(/[^\n]/g, ' ');
      i = end + 2;
    } else {
      out += c;
      i++;
    }
  }
  return out;
}

function skipLiteral(src, i) {
  const quote = src[i];
  let j = i + 1;
  while (j < src.length && src[j] !== quote) j += src[j] === '\\' ? 2 : 1;
  return j + 1;
}

function unescapeCpp(body) {
  return body.replace(/\\(.)/g, (_, ch) => ({ n: '\n', t: '\t', 0: '\0' })[ch] ?? ch);
}

// Index just past the bracket that closes the one at `open`, skipping literals.
function matchBracket(src, open) {
  const pairs = { '(': ')', '[': ']', '{': '}' };
  const stack = [];
  for (let i = open; i < src.length; i++) {
    const c = src[i];
    if (c === '"' || c === '\'') {
      i = skipLiteral(src, i) - 1;
    } else if (pairs[c]) {
      stack.push(pairs[c]);
    } else if (c === ')' || c === ']' || c === '}') {
      if (stack.pop() !== c) die(`unbalanced '${c}' at offset ${i}`);
      if (stack.length === 0) return i + 1;
    }
  }
  return die(`unterminated bracket at offset ${open}`);
}

// Reads up to the ';' that ends the statement starting at `start`.
function statementEnd(src, start) {
  for (let i = start; i < src.length; i++) {
    const c = src[i];
    if (c === '"' || c === '\'') i = skipLiteral(src, i) - 1;
    else if (c === '(' || c === '[' || c === '{') i = matchBracket(src, i) - 1;
    else if (c === ';') return i;
  }
  return die('unterminated statement');
}

// Skips a template argument list starting at the '<' at `open`.
function skipAngles(src, open) {
  let depth = 0;
  for (let i = open; i < src.length; i++) {
    if (src[i] === '<') depth++;
    else if (src[i] === '>' && --depth === 0) return i + 1;
  }
  return die('unterminated template argument list');
}

// ---------------------------------------------------------------------------------------------
// Boost.Spirit X3 grammar extraction
// ---------------------------------------------------------------------------------------------

const UINT32 = { minimum: 0, maximum: 4294967295 };
const INT32 = { minimum: -2147483648, maximum: 2147483647 };

// Integer parsers reject values that do not fit their C++ type. 64-bit types get no maximum: it
// cannot be written exactly as a JavaScript number.
const PRIMITIVES = {
  'x3::bool_': { prim: 'bool' },
  'x3::uint_': { prim: 'uint', bounds: UINT32 },
  'x3::ushort_': { prim: 'uint', bounds: { minimum: 0, maximum: 65535 } },
  'x3::ulong_': { prim: 'uint', bounds: { minimum: 0 } },
  'x3::short_': { prim: 'int', bounds: { minimum: -32768, maximum: 32767 } },
  'x3::int_': { prim: 'int', bounds: INT32 },
  'x3::long_': { prim: 'int' },
  'x3::double_': { prim: 'real' },
  'x3::float_': { prim: 'real' },
};

// Declarations, keyed by fully qualified name. Values are { file, ns, kind, ... }.
const decls = new Map();

function namespaceAt(nsEvents, offset) {
  let stack = [];
  for (const ev of nsEvents) {
    if (ev.offset > offset) break;
    stack = ev.stack;
  }
  return stack.join('::');
}

function namespaceEvents(src) {
  const events = [];
  const stack = [];
  const openers = [];
  let depth = 0;
  const re = /namespace\s+([\w:]+)\s*\{|[{}]|"(?:\\.|[^"\\])*"|'(?:\\.|[^'\\])*'/g;
  for (let m; (m = re.exec(src)); ) {
    if (m[1]) {
      depth++;
      const parts = m[1].split('::');
      stack.push(...parts);
      openers.push({ depth, count: parts.length });
      events.push({ offset: m.index, stack: [...stack] });
    } else if (m[0] === '{') {
      depth++;
    } else if (m[0] === '}') {
      const top = openers[openers.length - 1];
      if (top && top.depth === depth) {
        openers.pop();
        stack.splice(stack.length - top.count, top.count);
        events.push({ offset: m.index, stack: [...stack] });
      }
      depth--;
    }
  }
  return events;
}

function loadGrammarFile(file) {
  const src = stripComments(read(file));
  const nsEvents = namespaceEvents(src);
  const re = /(?:inline\s+)?const\s+auto\s+(\w+)\s*=/g;
  for (let m; (m = re.exec(src)); ) {
    const ns = namespaceAt(nsEvents, m.index);
    const name = m[1].replace(/_def$/, '');
    const start = m.index + m[0].length;
    const end = statementEnd(src, start);
    const text = src.slice(start, end).trim();
    const line = src.slice(0, m.index).split('\n').length;
    decls.set(`${ns}::${name}`, { file, line, ns, name, ...classifyDeclaration(text) });
    re.lastIndex = end;
  }
  // Parser objects declared with an explicit type, e.g. x3::uint_parser<std::size_t> size_t_{};
  const typed = /(?:inline\s+)?const\s+x3::(real|uint|int)_parser<([^;]*?)>\s+(\w+)\s*\{\s*\}/g;
  for (let m; (m = typed.exec(src)); ) {
    const ns = namespaceAt(nsEvents, m.index);
    if (!['double, json_policy', 'std::size_t'].includes(m[2])) {
      // only an error if an option uses it
      decls.set(`${ns}::${m[3]}`, { file, ns, name: m[3], kind: 'unsupported', text: `unknown range or format of x3::${m[1]}_parser<${m[2]}>` });
      continue;
    }
    decls.set(`${ns}::${m[3]}`, { file, ns, name: m[3], kind: 'prim', prim: m[1], ...(m[1] === 'uint' ? { bounds: { minimum: 0 } } : {}) });
  }
}

function classifyDeclaration(text) {
  if (/^\[\]\s*\(\s*\)/.test(text) && text.includes('x3::symbols<')) {
    const addAt = text.indexOf('.add(');
    if (addAt < 0) die('symbol table without .add()');
    if (/\badd\s*\(/.test(text.slice(addAt + 5))) die(`symbol table with more than one .add() statement: ${text.slice(addAt, statementEnd(text, addAt))}`);
    const chainEnd = statementEnd(text, addAt);
    const keys = [...text.slice(addAt, chainEnd).matchAll(/\(\s*"((?:\\.|[^"\\])*)"/g)].map((k) => unescapeCpp(k[1]));
    let entries = 0;
    for (let i = addAt + 4; i < chainEnd && text[i] === '('; entries++) {
      i = matchBracket(text, i);
      while (/\s/.test(text[i])) i++;
    }
    if (entries !== keys.length || /\+=/.test(text)) die(`symbol table with a key that is not a string literal: ${text.slice(addAt, chainEnd)}`);
    return { kind: 'symbols', keys };
  }
  let expr = text;
  if (expr.startsWith('x3::rule<')) {
    const afterArgs = skipAngles(expr, expr.indexOf('<'));
    const rest = expr.slice(afterArgs).trim();
    const m = /^\{\s*"[^"]*"\s*\}\s*=/.exec(rest);
    if (!m) return { kind: 'unsupported', text };
    expr = rest.slice(m[0].length).trim();
  }
  return { kind: 'expr', text: expr };
}

// Tokenizer for the expression subset used by the grammars.
function tokenize(text) {
  const tokens = [];
  const re = /\s*(?:("(?:\\.|[^"\\])*")|('(?:\\.|[^'\\])*')|([A-Za-z_]\w*(?:::[A-Za-z_]\w*)*)|(\d+)|(>>|\S))/y;
  let pos = 0;
  while (pos < text.length) {
    re.lastIndex = pos;
    const m = re.exec(text);
    if (!m) {
      if (/^\s*$/.test(text.slice(pos))) break;
      die(`cannot tokenize near "${text.slice(pos, pos + 30)}"`);
    }
    pos = re.lastIndex;
    if (m[1]) tokens.push({ t: 'str', v: unescapeCpp(m[1].slice(1, -1)), raw: m[1] });
    else if (m[2]) tokens.push({ t: 'chr', v: unescapeCpp(m[2].slice(1, -1)), raw: m[2] });
    else if (m[3]) tokens.push({ t: 'id', v: m[3] });
    else if (m[4]) tokens.push({ t: 'num', v: Number(m[4]) });
    else tokens.push({ t: 'op', v: m[5] });
  }
  return tokens;
}

// Pratt parser. Semantic actions (p[...]) are skipped, x3::attr(...) is an epsilon.
function parseExpression(text, where) {
  const tokens = tokenize(text);
  let i = 0;
  const peek = () => tokens[i];
  const isOp = (v) => tokens[i] && tokens[i].t === 'op' && tokens[i].v === v;
  const expect = (v) => {
    if (!isOp(v)) die(`${where}: expected '${v}' near token ${i} of: ${text.slice(0, 120)}`);
    i++;
  };
  const skipGroup = () => {
    // skip a balanced (...) / [...] starting at the current token
    const open = tokens[i].v;
    const close = { '(': ')', '[': ']' }[open];
    let depth = 0;
    do {
      const tk = tokens[i++];
      if (!tk) die(`${where}: unbalanced '${open}'`);
      if (tk.t === 'op' && (tk.v === '(' || tk.v === '[' || tk.v === '{')) depth++;
      if (tk.t === 'op' && (tk.v === ')' || tk.v === ']' || tk.v === '}')) depth--;
    } while (depth > 0);
    return close;
  };
  const BINARY = { '|': 1, '>': 3, '>>': 4, '%': 5 };

  function primary() {
    const tk = tokens[i++];
    if (!tk) die(`${where}: unexpected end of expression`);
    let node;
    if (tk.t === 'op' && ['-', '*', '+', '!'].includes(tk.v)) {
      const operand = primary();
      node = { '-': { t: 'opt', x: operand }, '*': { t: 'star', x: operand }, '+': { t: 'plus', x: operand } }[tk.v];
      if (!node) die(`${where}: unsupported unary '${tk.v}'`);
      return node;
    } else if (tk.t === 'op' && tk.v === '(') {
      node = expr(0);
      expect(')');
    } else if (tk.t === 'str' || tk.t === 'chr') {
      node = { t: 'lit', s: tk.v };
    } else if (tk.t === 'id' && tk.v === 'x3::lit') {
      expect('(');
      const arg = tokens[i++];
      if (!arg || (arg.t !== 'str' && arg.t !== 'chr')) die(`${where}: x3::lit expects a literal`);
      expect(')');
      node = { t: 'lit', s: arg.v };
    } else if (tk.t === 'id' && tk.v === 'x3::attr') {
      skipGroup();
      node = { t: 'eps' };
    } else if (tk.t === 'id' && tk.v === 'x3::char_') {
      if (!isOp('(')) die(`${where}: bare x3::char_ is not supported`);
      expect('(');
      const arg = tokens[i++];
      expect(')');
      node = arg.t === 'str' ? { t: 'charset', chars: spiritCharSet(arg.v) } : { t: 'lit', s: arg.v };
    } else if (tk.t === 'id' && tk.v === 'x3::repeat') {
      expect('(');
      const count = tokens[i++];
      expect(')');
      expect('[');
      const inner = expr(0);
      expect(']');
      node = { t: 'repeat', n: count.t === 'num' ? count.v : resolveConstant(count.v), x: inner };
    } else if (tk.t === 'id' && PRIMITIVES[tk.v]) {
      node = { t: 'prim', ...PRIMITIVES[tk.v] };
    } else if (tk.t === 'id' && tk.v.startsWith('x3::')) {
      die(`${where}: unsupported X3 construct ${tk.v}`);
    } else if (tk.t === 'id') {
      node = { t: 'ref', name: tk.v };
    } else {
      die(`${where}: unexpected token '${tk.v}'`);
    }
    // postfix semantic actions: p[(lambda)] or p[name]
    while (isOp('[')) skipGroup();
    return node;
  }

  function expr(minPrec) {
    let left = primary();
    for (;;) {
      const tk = peek();
      if (!tk || tk.t !== 'op' || !(tk.v in BINARY) || BINARY[tk.v] < minPrec) break;
      const prec = BINARY[tk.v];
      i++;
      const right = expr(prec + 1);
      if (tk.v === '|') left = { t: 'alt', items: [...(left.t === 'alt' ? left.items : [left]), right] };
      else if (tk.v === '%') left = { t: 'list', x: left, sep: right };
      else left = { t: 'seq', items: [...(left.t === 'seq' ? left.items : [left]), right] };
    }
    return left;
  }

  const node = expr(0);
  if (i !== tokens.length) die(`${where}: trailing tokens in: ${text.slice(0, 120)}`);
  return node;
}

// Mirrors boost::spirit::x3::char_set's definition-string parser: "a-z" is a range, a reversed
// range (e.g. ".-" ) selects nothing, and the end of a range can start the next one.
function spiritCharSet(def) {
  const set = new Set();
  const addRange = (a, b) => {
    for (let c = a.charCodeAt(0); c <= b.charCodeAt(0); c++) set.add(String.fromCharCode(c));
  };
  let pos = 0;
  let ch = def[pos++];
  while (ch !== undefined) {
    let next = def[pos++];
    if (next === '-') {
      next = def[pos++];
      if (next === undefined) {
        set.add(ch);
        set.add('-');
        break;
      }
      addRange(ch, next);
    } else {
      set.add(ch);
    }
    ch = next;
  }
  return [...set].sort();
}

const constantCache = new Map();
function resolveConstant(name) {
  const short = name.split('::').pop();
  if (!constantCache.has(short)) {
    const re = new RegExp(`constexpr\\s[\\w:\\s]*?\\b${short}\\s*=\\s*(\\d+)\\s*;`, 'g');
    const values = [...listFiles('include'), ...listFiles('src/engine')].flatMap((file) => [...read(file).matchAll(re)].map((m) => Number(m[1])));
    if (new Set(values).size !== 1) die(`cannot resolve constant ${name} (${values.length} definitions)`);
    constantCache.set(short, values[0]);
  }
  return constantCache.get(short);
}

// Fills placeholders in the hand-written text with values from the code: {{CONSTANT}},
// {{CONSTANT * CONSTANT}}, {{CONSTANT / 2}} (rounded up), or a name in `known`.
function fillConstants(value, known) {
  if (typeof value === 'string') {
    return value.replace(/\{\{\s*([^{}]+?)\s*\}\}/g, (_, expression) => {
      const [product, divisor = '1'] = expression.split('/');
      return known.get(expression) ?? String(Math.ceil(product.split('*').reduce((n, name) => n * resolveConstant(name.trim()), 1) / Number(divisor)));
    });
  }
  if (Array.isArray(value)) return value.map((v) => fillConstants(v, known));
  if (value && typeof value === 'object') return Object.fromEntries(Object.entries(value).map(([k, v]) => [k, fillConstants(v, known)]));
  return value;
}

// Constants that are also written out in documentation that is not generated from the spec.
const DOCUMENTED_CONSTANTS = [
  {
    name: 'DP_MAX_FEASIBLE',
    sentence: /exact|heuristic/i,
    pattern: /(\d+) (?:waypoints|directional states)/g,
    files: ['docs/http.md', 'src/nodejs/node_osrm.cpp', 'src/python/src/osrm_nb.cpp', 'src/python/osrm/osrm_ext.pyi'],
  },
  { name: 'MAX_BROKEN_STATES', sentence: /timestamps/, pattern: /(\d+) times the median time between points/g, files: ['docs/http.md', 'src/nodejs/node_osrm.cpp'] },
];

function checkDocumentedConstants() {
  for (const { name, sentence, pattern, files } of DOCUMENTED_CONSTANTS) {
    const value = resolveConstant(name);
    for (const file of files) {
      // join wrapped comment lines and adjacent string literals
      const source = read(file);
      const text = file.endsWith('.cpp') ? source.replace(/"\s*\n\s*"/g, '').replace(/\r?\n \* /g, ' ') : source;
      const found = text.split(/\n|(?<=\.)\s/).filter((s) => sentence.test(s)).flatMap((s) => [...s.matchAll(pattern)]);
      if (!found.length) fail(`${file}: no text matches ${pattern}; update DOCUMENTED_CONSTANTS in scripts/build_openapi.js`);
      for (const m of found) if (Number(m[1]) !== value) fail(`${file}: "${m[0]}" is out of date, ${name} is ${value}`);
    }
  }
}

function listFiles(dir) {
  const out = [];
  for (const entry of readdirSync(join(ROOT, dir), { withFileTypes: true })) {
    const path = `${dir}/${entry.name}`;
    if (entry.isDirectory()) out.push(...listFiles(path));
    else if (/\.(hpp|h|cpp)$/.test(entry.name)) out.push(path);
  }
  return out.sort();
}

// Finds the declaration a name refers to from inside namespace `fromNs`.
function lookup(name, fromNs) {
  const parts = name.split('::');
  const short = parts.pop();
  const qualifier = parts.join('::');
  const candidates = [...decls.values()].filter(
    (d) => d.name === short && (qualifier ? d.ns === qualifier || d.ns.endsWith(`::${qualifier}`) : true),
  );
  if (!qualifier) {
    // innermost enclosing namespace wins
    const scopes = fromNs.split('::');
    for (let n = scopes.length; n > 0; n--) {
      const ns = scopes.slice(0, n).join('::');
      const hit = candidates.find((d) => d.ns === ns);
      if (hit) return hit;
    }
  }
  if (candidates.length === 1) return candidates[0];
  return die(`cannot resolve '${name}' from namespace ${fromNs} (${candidates.length} candidates)`);
}

const astCache = new Map();
function declAst(decl) {
  const key = `${decl.ns}::${decl.name}`;
  if (!astCache.has(key)) {
    if (decl.kind !== 'expr') die(`${decl.file}: ${decl.name} is not a parser expression${decl.kind === 'unsupported' ? `: ${decl.text}` : ''}`);
    astCache.set(key, parseExpression(decl.text, `${decl.file}:${decl.line} ${decl.name}`));
  }
  return astCache.get(key);
}

// Replaces refs by their definitions (keeping symbol tables and primitives as leaves).
function resolve(node, ns) {
  switch (node.t) {
  case 'ref': {
    const d = lookup(node.name, ns);
    if (d.kind === 'symbols') return { t: 'symbols', name: d.name, keys: d.keys };
    if (d.kind === 'prim') return { t: 'prim', prim: d.prim, ...(d.bounds ? { bounds: d.bounds } : {}) };
    return { ...resolve(declAst(d), d.ns), rule: d.name };
  }
  case 'alt':
    return { ...node, items: node.items.map((x) => resolve(x, ns)) };
  case 'seq': {
    // x3::attr(...) only synthesizes an attribute; drop it so "lit >> attr" is just the literal
    const items = node.items.map((x) => resolve(x, ns)).filter((x) => x.t !== 'eps');
    return items.length === 1 ? items[0] : { ...node, items };
  }
  case 'list':
    return { ...node, x: resolve(node.x, ns), sep: resolve(node.sep, ns) };
  case 'opt':
  case 'star':
  case 'plus':
  case 'repeat':
    return { ...node, x: resolve(node.x, ns) };
  default:
    return node;
  }
}

// Regular expression for the decimal integers 0..max, without leading zeros.
function upToRegex(max) {
  const digits = String(max);
  const range = (from, to) => (from === to ? from : `[${from}-${to}]`);
  const any = (n) => (n === 0 ? '' : n === 1 ? '[0-9]' : `[0-9]{${n}}`);
  const options = [digits];
  for (let k = digits.length - 1; k >= 0; k--) {
    // same length, equal up to digit k and smaller there
    const lowest = k === 0 && digits.length > 1 ? '1' : '0';
    if (digits[k] > lowest) options.push(digits.slice(0, k) + range(lowest, String(digits[k] - 1)) + any(digits.length - k - 1));
  }
  if (digits.length === 2) options.push('[0-9]');
  else if (digits.length > 2) options.push(`[0-9]{1,${digits.length - 1}}`);
  return `(?:${options.join('|')})`;
}

// Whether the URL grammar, which runs before the grammars of the services, lets a character through.
function urlAllows(char) {
  const src = stripComments(read('src/server/api/url_parser.cpp'));
  const sets = ['polyline_chars', 'all_chars'].map((name) => new RegExp(`const auto ${name} =[^;]*?x3::char_\\(("(?:\\\\.|[^"\\\\])*")\\)`).exec(src)?.[1]);
  if (sets.includes(undefined)) die('cannot find the characters allowed by src/server/api/url_parser.cpp');
  return sets.some((set) => new RegExp(charClass(spiritCharSet(unescapeCpp(set.slice(1, -1))))).test(char));
}

function integerRegex({ prim, bounds = {} }) {
  const bounded = bounds.minimum === 0 && bounds.maximum !== undefined;
  if (prim === 'uint') return bounded ? `0*${upToRegex(bounds.maximum)}` : '[0-9]+';
  const plus = urlAllows('+');
  return bounded ? `(?:${plus ? '\\+?' : ''}0*${upToRegex(bounds.maximum)}|-0+)` : `${plus ? '[+-]' : '-'}?[0-9]+`;
}

// Regular expression for the language a (resolved) node accepts. Spirit is a PEG parser, so for
// a few inputs the regex is slightly more permissive than the grammar; it never rejects input
// the grammar accepts.
function toRegex(node) {
  const esc = (s) => s.replace(/[.*+?^${}()|[\]\\/]/g, '\\$&');
  switch (node.t) {
  case 'lit':
    return esc(node.s);
  case 'eps':
    return '';
  case 'symbols':
    return `(?:${[...node.keys].sort((a, b) => b.length - a.length || (a < b ? -1 : 1)).map(esc).join('|')})`;
  case 'prim':
    return {
      bool: '(?:true|false)',
      uint: integerRegex(node),
      int: integerRegex(node),
      real: `${urlAllows('+') ? '[+-]' : '-'}?(?:[0-9]+(?:\\.[0-9]*)?|\\.[0-9]+)`,
    }[node.prim];
  case 'charset':
    return charClass(node.chars);
  case 'seq':
    return node.items.map(toRegex).join('');
  case 'alt':
    return `(?:${node.items.map(toRegex).join('|')})`;
  case 'list': {
    const item = toRegex(node.x);
    return `(?:${item})(?:${toRegex(node.sep)}(?:${item}))${node.minItems > 1 ? `{${node.minItems - 1},}` : '*'}`;
  }
  case 'opt':
    return `(?:${toRegex(node.x)})?`;
  case 'star':
    return `(?:${toRegex(node.x)})*`;
  case 'plus':
    return `(?:${toRegex(node.x)})+`;
  case 'repeat':
    return `(?:${toRegex(node.x)}){${node.n}}`;
  default:
    return die(`cannot build a regex for node type ${node.t}`);
  }
}

function charClass(chars) {
  // collapse consecutive code points into ranges
  const codes = chars.map((c) => c.charCodeAt(0)).sort((a, b) => a - b);
  const escChar = (code) => {
    const c = String.fromCharCode(code);
    return /[\\\]^-]/.test(c) ? `\\${c}` : c;
  };
  let out = '';
  for (let k = 0; k < codes.length; ) {
    let j = k;
    while (j + 1 < codes.length && codes[j + 1] === codes[j] + 1) j++;
    out += j - k >= 2 ? `${escChar(codes[k])}-${escChar(codes[j])}` : codes.slice(k, j + 1).map(escChar).join('');
    k = j + 1;
  }
  return `[${out}]`;
}

// A URL example as the value its schema describes, e.g. "true" -> true for a boolean option.
function typedExample(schema, value) {
  const variants = schema.anyOf || [schema];
  if (value === 'true' || value === 'false') {
    if (variants.some((v) => v.type === 'boolean')) return value === 'true';
  } else if (/^-?[0-9]+$/.test(value) && variants.some((v) => v.type === 'integer' || v.type === 'number')) {
    return Number(value);
  } else if (/^[+-]?[0-9.]+$/.test(value) && variants.some((v) => v.type === 'number')) {
    return Number(value);
  }
  return value;
}

// JSON schema (as used for an OpenAPI query/path parameter) for a resolved value node.
function valueSchema(node) {
  switch (node.t) {
  case 'symbols':
    return { type: 'string', enum: [...node.keys] };
  case 'lit':
    return { type: 'string', enum: [node.s] };
  case 'prim':
    return {
      bool: { type: 'boolean' },
      uint: { type: 'integer', ...node.bounds },
      int: { type: 'integer', ...node.bounds },
      real: { type: 'number', ...node.bounds },
    }[node.prim];
  case 'alt': {
    const variants = [];
    for (const item of node.items) {
      const s = valueSchema(item);
      for (const v of s.anyOf || [s]) {
        const prev = variants.find((p) => p.enum && v.enum && p.type === v.type);
        if (prev) prev.enum = [...new Set([...prev.enum, ...v.enum])];
        else variants.push(v);
      }
    }
    return variants.length === 1 ? variants[0] : { anyOf: variants };
  }
  case 'list': {
    const sep = node.sep.t === 'lit' ? node.sep.s : die('list separator must be a literal');
    const allowEmpty = node.x.t === 'opt' || node.x.t === 'star';
    const item = node.x.t === 'opt' ? node.x.x : node.x;
    const items = node.x.t === 'star' ? { type: 'string', pattern: `^${toRegex(node.x)}$` } : valueSchema(item);
    return {
      type: 'string',
      pattern: `^${toRegex(node)}$`,
      'x-osrm-list': { separator: sep, emptyItems: allowEmpty, items },
    };
  }
  default:
    return { type: 'string', pattern: `^${toRegex(node)}$` };
  }
}

// Applies a constraint found by loadRules() to a grammar node:
//   minimum, maximum, exclusiveMinimum   bounds of a number
//   minItems                             shortest list
//   elements                             bounds of each number in a tuple, e.g. "value,range"
function constrainNode(node, constraint, where) {
  const { minItems, elements, ...bounds } = constraint;
  let applied = false;
  const visit = (n, tuple) => {
    if (n.t === 'prim' && n.prim !== 'bool') {
      const extra = tuple ? tuple.shift() : bounds;
      if (!extra || !Object.keys(extra).length) return n;
      applied = true;
      return { ...n, bounds: { ...n.bounds, ...extra } };
    }
    if (n.t === 'list') {
      const x = visit(n.x, elements ? [...elements] : tuple);
      if (minItems) applied = true;
      return { ...n, x, ...(minItems ? { minItems } : {}) };
    }
    if (n.items) return { ...n, items: n.items.map((x) => visit(x, tuple)) };
    if (n.x) return { ...n, x: visit(n.x, tuple) };
    return n;
  };
  const out = visit(node);
  if (!applied) die(`${where}: constraint does not apply to the grammar`);
  return out;
}

// The same for a JSON schema extracted from the POST parser.
function constrainSchema(schema, constraint, where) {
  const { minItems, elements, ...bounds } = constraint;
  let applied = false;
  const tuple = (s) => {
    if (s.anyOf) return { ...s, anyOf: s.anyOf.map(tuple) };
    if (s.type !== 'array' || s.minItems !== elements.length) return s;
    applied = true;
    // no `items: false`: maxItems says the same, and some tools do not read boolean schemas
    const { items, ...rest } = s;
    return { ...rest, prefixItems: elements.map((e) => ({ ...items, ...e })) };
  };
  const visit = (s) => {
    if (s.anyOf) return { ...s, anyOf: s.anyOf.map(visit) };
    if (s.type === 'array') {
      const out = { ...s };
      if (minItems) {
        out.minItems = minItems;
        applied = true;
      }
      if (elements) out.items = tuple(s.items);
      return out;
    }
    if (!['integer', 'number'].includes(s.type) || !Object.keys(bounds).length) return s;
    applied = true;
    return { ...s, ...bounds };
  };
  const out = visit(schema);
  if (!applied) die(`${where}: constraint does not apply to the JSON shape`);
  return out;
}

function applyConstraints(model) {
  for (const svc of model.services) {
    if (svc.tile) continue;
    for (const [name, c] of svc.rules.constraints) {
      if (name === 'coordinates') svc.get.coordinates = constrainNode(svc.get.coordinates, c, `${svc.name}.coordinates (get)`);
      if (svc.get.params.has(name)) svc.get.params.set(name, constrainNode(svc.get.params.get(name), c, `${svc.name}.${name} (get)`));
      const info = svc.json?.get(name);
      if (info) svc.json.set(name, { ...info, schema: constrainSchema(info.schema, c, `${svc.name}.${name} (post)`) });
    }
  }
}

// Splits a service root rule "query > format > -('?' > (A | B | ...) % '&')" into its parts.
function analyzeRootRule(rootDecl) {
  const root = resolve(declAst(rootDecl), rootDecl.ns);
  if (root.t !== 'seq' || root.items.length !== 3) die(`${rootDecl.file}: unexpected root rule shape`);
  const [query, format, options] = root.items;
  if (options.t !== 'opt' || options.x.t !== 'seq' || options.x.items[0].s !== '?') die(`${rootDecl.file}: unexpected options shape`);
  const list = options.x.items[1];
  if (list.t !== 'list' || list.sep.s !== '&') die(`${rootDecl.file}: options must be a '&' separated list`);

  const params = new Map();
  const collect = (node) => {
    if (node.t === 'alt') return node.items.forEach(collect);
    if (node.t === 'seq' && node.items[0].t === 'lit' && node.items[0].s.endsWith('=')) {
      const name = node.items[0].s.slice(0, -1);
      const value = node.items.length === 2 ? node.items[1] : { t: 'seq', items: node.items.slice(1) };
      if (params.has(name)) die(`${rootDecl.file}: option ${name} appears twice`);
      params.set(name, value);
      return undefined;
    }
    return die(`${rootDecl.file}: cannot interpret option alternative (${node.rule || node.t})`);
  };
  collect(list.x);
  return { coordinates: query, format, params };
}

// ---------------------------------------------------------------------------------------------
// JSON POST parser extraction
// ---------------------------------------------------------------------------------------------

// The only ways the JSON parser may look at a value. Anything else, e.g. HasMember("x") or doc["x"],
// could read an option that jsonKeys() below does not see, so it stops the generation.
const RAPIDJSON_METHODS = new Set([
  'FindMember', 'MemberEnd', 'Size', 'Parse', 'HasParseError', 'GetParseError',
  'IsNull', 'IsBool', 'IsInt', 'IsUint', 'IsUint64', 'IsNumber', 'IsString', 'IsArray', 'IsObject',
  'GetBool', 'GetInt', 'GetUint', 'GetUint64', 'GetDouble', 'GetString', 'GetStringLength', 'GetArray',
]);
const RAPIDJSON_NAMES = new Set(['Value', 'Document', 'GetParseError_En', 'kParseIterativeFlag']);

function checkJsonAccess(file, src) {
  const reject = (m, what) =>
    die(`${file}:${src.slice(0, m.index).split('\n').length}: unsupported JSON access ${what}; read options with FindMember("name")`);
  for (const m of src.matchAll(/(?:\.|->)\s*([A-Z]\w*)\s*(?:<[^<>()]*>\s*)?\(/g)) {
    if (!RAPIDJSON_METHODS.has(m[1])) reject(m, `${m[1]}()`);
  }
  for (const m of src.matchAll(/\b(?:rj|rapidjson)::(\w+)/g)) {
    if (!RAPIDJSON_NAMES.has(m[1])) reject(m, m[0]);
  }
  for (const m of src.matchAll(/(?:->|\.)\s*value\s*(?:\[\s*\d+\s*\]\s*)?[!=]=|[!=]=\s*\w+\s*(?:->|\.)\s*value\b(?!\s*\.)/g)) reject(m, `comparison "${m[0]}"`);
  for (const m of src.matchAll(/FindMember\s*\((?!"(?:\\.|[^"\\])*"\))[^)]*\)/g)) reject(m, m[0]);
  const stringViews = [...new Set([...src.matchAll(/\bstring_view (\w+)/g)].map((m) => m[1]))];
  // checks of a value that the generator does not read, and would otherwise leave out of the spec
  for (const re of [
    /!=\s*"|"\s*[!=]=|\.compare\(/g, // strings are compared with == "literal"
    new RegExp(`(?:\\b(?:${stringViews.join('|')})|\\})\\s*[!=]=\\s*(?!")[\\w:]+`, 'g'), // and not with a constant
    /\.(?:Size|Get\w+)\(\)\s*(?:[<>]=?)|(?:<|(?<!-)>)=?\s*[\w>-]+\.(?:Size|Get\w+)\(\)/g, // limits belong into IsValid()
    /\.Get(?!String\b)\w+\(\)\s*[!=]=/g,
    /if\((?!!)[\w>[\]-]+\.Is\w+\(\)\)\s*\{?\s*return fail/g, // a type that is refused
  ]) {
    for (const m of src.matchAll(re)) reject(m, `check "${m[0].trim()}"`);
  }
  // subscripts: only tuple elements such as value[0]
  const blank = src.replace(/"(?:\\.|[^"\\])*"|'(?:\\.|[^'\\])*'/g, (l) => l[0] + '_'.repeat(l.length - 2) + l[0]);
  for (const m of blank.matchAll(/[\w)\]]+\s*\[(?!\s*\d+\s*\])[^\]]*\]/g)) reject(m, src.slice(m.index, m.index + m[0].length));
}

// Closes up the white space around . -> :: ( [ and in front of ) ], so that all checks below see the
// same spelling. Literals stay as they are, and line breaks move behind the next ; { or }, which keeps
// the line numbers of later statements.
function normalizeSpacing(src) {
  let moved = '';
  return src.replace(/"(?:\\.|[^"\\])*"|'(?:\\.|[^'\\])*'|\s*(\.|->|::|[([])\s*|\s*([)\]])|[;{}]/g, (match, open, close) => {
    if (open || close) {
      moved += match.replace(/[^\n]/g, '');
      return open || close;
    }
    if (!';{}'.includes(match)) return match; // a literal
    const lines = moved;
    moved = '';
    return match + lines;
  });
}

// Splits json_parameters_parser.cpp into functions: helpers (by name) and parseJSONParameters
// specializations (by parameter type).
function loadJsonParser(file) {
  const src = normalizeSpacing(stripComments(read(file)));
  checkJsonAccess(file, src);
  const helpers = new Map();
  const specializations = new Map();
  const re = /(?:^|\n)\s*(?:template\s*<>\s*)?((?:std::optional<[\w:]+>|bool|std::nullopt_t|[\w:]+))\s+(\w+)\s*\(([^)]*)\)\s*\{/g;
  for (let m; (m = re.exec(src)); ) {
    const bodyStart = m.index + m[0].length - 1;
    const bodyEnd = matchBracket(src, bodyStart);
    const body = src.slice(bodyStart, bodyEnd);
    const params = m[3].split(',').map((p) => p.trim().split(/[\s&*]+/).pop());
    if (m[2] === 'parseJSONParameters') {
      const type = /std::optional<engine::api::(\w+)>/.exec(m[1]);
      if (!type) die(`${file}: unexpected parseJSONParameters return type ${m[1]}`);
      specializations.set(type[1], { body });
    } else {
      helpers.set(m[2], { params, body });
    }
    re.lastIndex = bodyEnd;
  }
  const count = (text) => text.split('FindMember(').length - 1;
  const found = [...helpers.values(), ...specializations.values()].reduce((n, f) => n + count(f.body), 0);
  if (found !== count(src)) die(`${file}: ${count(src) - found} FindMember() calls are outside the functions that were recognized`);
  return { file, helpers, specializations };
}

// Shape facts collected per nesting level (0 = member value, 1 = array item, 2 = tuple element).
function newLevel() {
  return { checks: new Set(), strings: new Set(), size: null, prefixes: new Set(), suffixes: new Set() };
}

// Analyzes how a code fragment inspects the rapidjson values bound to `bindings` (name -> level).
function analyzeValueCode(code, bindings, levels, jsonParser, lambdas = new Map()) {
  const level = (n) => {
    while (levels.length <= n) levels.push(newLevel());
    return levels[n];
  };
  const names = new Map(bindings);
  const receiver = (expr) => {
    const m = /^([A-Za-z_]\w*(?:->value)?)(?:\[(\d+)\])?$/.exec(expr.trim());
    if (!m || !names.has(m[1])) return null;
    return names.get(m[1]) + (m[2] !== undefined ? 1 : 0);
  };

  // local lambdas taking a string_view, e.g. const auto to_type = [](std::string_view v) ...
  for (const m of code.matchAll(/const\s+auto\s+(\w+)\s*=\s*\[\]\s*\(\s*std::string_view\s+(\w+)\s*\)[^{]*\{/g)) {
    const open = m.index + m[0].length - 1;
    lambdas.set(m[1], { params: [m[2]], body: code.slice(open, matchBracket(code, open)) });
  }
  // loop variables over arrays: for (const auto &x : R.GetArray())
  for (const m of code.matchAll(/for\s*\(\s*const\s+auto\s*&\s*(\w+)\s*:\s*([\w>-]+)\.GetArray\(\)\s*\)/g)) {
    const r = receiver(m[2]);
    if (r !== null) names.set(m[1], r + 1);
  }
  // string views over a value: std::string_view s{R.GetString(), ...} / const std::string_view s{...}
  for (const m of code.matchAll(/std::string_view\s+(\w+)\s*\{\s*([\w>-]+)\.GetString\(\)/g)) {
    const r = receiver(m[2]);
    if (r !== null) names.set(m[1], r);
  }
  // string-view parameters of helpers are bound by the caller
  for (const m of code.matchAll(/\b([A-Za-z_][\w>-]*(?:\[\d+\])?)\.(Is\w+)\(\)/g)) {
    const r = receiver(m[1]);
    if (r === null) die(`${jsonParser.file}: ${m[0]} checks a value the generator does not follow; use the iterator or the loop variable`);
    level(r).checks.add(m[2].slice(2));
  }
  for (const m of code.matchAll(/\b([A-Za-z_][\w>-]*)\.Size\(\)\s*[!=]=\s*(\d+)/g)) {
    const r = receiver(m[1]);
    if (r !== null) level(r).size = Number(m[2]);
  }
  // comparisons with string literals: std::string_view{R.GetString()} == "x" or v == "x"
  for (const m of code.matchAll(/(?:std::string_view\s*\{\s*([\w>-]+)\.GetString\(\)\s*\}|\b(\w+))\s*==\s*"((?:\\.|[^"\\])*)"/g)) {
    const r = receiver(m[1] || m[2]);
    if (r !== null) level(r).strings.add(unescapeCpp(m[3]));
  }
  // polyline-style strings: s.starts_with(prefix) && s.back() == ')'
  const constants = new Map(
    [...code.matchAll(/constexpr\s+std::string_view\s+(\w+)\s*=\s*"((?:\\.|[^"\\])*)"/g)].map((m) => [m[1], unescapeCpp(m[2])]),
  );
  for (const m of code.matchAll(/\b(\w+)\.starts_with\((\w+)\)/g)) {
    const r = receiver(m[1]);
    if (r !== null && constants.has(m[2])) level(r).prefixes.add(constants.get(m[2]));
  }
  for (const m of code.matchAll(/\b(\w+)\.back\(\)\s*==\s*'((?:\\.|[^'\\])*)'/g)) {
    const r = receiver(m[1]);
    if (r !== null) level(r).suffixes.add(unescapeCpp(m[2]));
  }
  // calls into helpers: helper(R, ...) or helper({R.GetString(), ...})
  for (const m of code.matchAll(/\b(\w+)\s*\(\s*(\{\s*)?([\w>-]+)(?:\.GetString\(\))?/g)) {
    const helper = lambdas.get(m[1]) || jsonParser.helpers.get(m[1]);
    if (!helper || ['parseDocument', 'fail', 'failOpt'].includes(m[1])) continue;
    const r = receiver(m[3]);
    if (r === null) continue;
    if (helper.body.includes('FindMember(')) die(`${jsonParser.file}: ${m[1]}() reads members of a nested object, which is not supported`);
    analyzeValueCode(helper.body, new Map([[helper.params[0], r]]), levels, jsonParser, lambdas);
  }
}

// Turns collected shape facts into a JSON schema.
function levelSchema(levels, n) {
  const lv = levels[n] || newLevel();
  const variants = [];
  const has = (c) => lv.checks.has(c);
  if (has('Null')) variants.push({ type: 'null' });
  if (has('Bool')) variants.push({ type: 'boolean' });
  if (has('Uint64')) variants.push({ type: 'integer', minimum: 0 });
  else if (has('Uint')) variants.push({ type: 'integer', ...UINT32 });
  else if (has('Int')) variants.push({ type: 'integer', ...INT32 });
  if (has('Number')) variants.push({ type: 'number' });
  if (has('String') || lv.strings.size || lv.prefixes.size) {
    const s = { type: 'string' };
    if (lv.prefixes.size) {
      const esc = (x) => x.replace(/[.*+?^${}()|[\]\\/]/g, '\\$&');
      const prefixes = [...lv.prefixes].sort((a, b) => b.length - a.length);
      s.pattern = `^(?:${prefixes.map(esc).join('|')}).*${[...lv.suffixes].map(esc).join('')}$`;
    } else if (lv.strings.size) {
      s.enum = [...lv.strings];
    }
    variants.push(s);
  }
  if (has('Array')) {
    const items = levelSchema(levels, n + 1);
    const a = { type: 'array', items };
    if (lv.size !== null) {
      a.minItems = lv.size;
      a.maxItems = lv.size;
    }
    variants.push(a);
  }
  if (variants.length === 0) die('cannot determine the accepted JSON shape');
  return variants.length === 1 ? variants[0] : { anyOf: variants };
}

// Returns Map(key -> { schema, required }) for one parameter type, following helper calls.
function jsonKeys(jsonParser, body, seen = new Set()) {
  const keys = new Map();
  for (const [, callee] of body.matchAll(/\b([\w:]+)(?:<[^<>()]*>)?\(doc\s*[,)]/g)) {
    if (!jsonParser.helpers.has(callee)) die(`${jsonParser.file}: ${callee}() gets the JSON body but is not defined in this file`);
  }
  for (const [callee, helper] of jsonParser.helpers) {
    if (seen.has(callee) || !new RegExp(`\\b${callee}(?:<[^<>()]*>)?\\(`).test(body)) continue;
    seen.add(callee);
    for (const [k, v] of jsonKeys(jsonParser, helper.body, seen)) keys.set(k, v);
  }
  const finds = [...body.matchAll(/FindMember\("((?:\\.|[^"\\])*)"\)/g)];
  finds.forEach((m, idx) => {
    const key = unescapeCpp(m[1]);
    // the code that inspects this member: up to the next FindMember (or the end of the function)
    const end = idx + 1 < finds.length ? finds[idx + 1].index : body.length;
    let fragment = body.slice(m.index, end);
    const blockStart = fragment.indexOf('{');
    if (blockStart >= 0 && /^FindMember\([^)]*\);\s*[\w>-]+\s*!=/.test(fragment)) {
      const blockEnd = matchBracket(fragment, blockStart);
      if (/^\s*else\b/.test(fragment.slice(blockEnd))) die(`${jsonParser.file}: the option '${key}' is read in an else branch, which is not supported`);
      fragment = fragment.slice(0, blockEnd);
    }
    const before = body.slice(Math.max(0, m.index - 80), m.index);
    const bound = /(?:const\s+auto\s+)?(\w+)\s*=\s*\w+\.\s*$/.exec(before);
    const iterName = bound ? bound[1] : 'it';
    const levels = [];
    analyzeValueCode(fragment, new Map([[`${iterName}->value`, 0]]), levels, jsonParser);
    const required = new RegExp(`${iterName}\\s*==\\s*\\w+\\.MemberEnd\\(\\)\\)\\s*return`).test(fragment);
    keys.set(key, { schema: levelSchema(levels, 0), required });
  });
  return keys;
}

// ---------------------------------------------------------------------------------------------
// Services, limits
// ---------------------------------------------------------------------------------------------

function loadServices() {
  const handler = stripComments(read('src/server/service_handler.cpp'));
  const services = [];
  for (const m of handler.matchAll(/service_map\["(\w+)"\]\s*=\s*std::make_unique<service::(\w+)>/g)) {
    const [, name, cls] = m;
    const base = cls.replace(/Service$/, '').replace(/[A-Z]/g, (c, i) => (i ? '_' : '') + c.toLowerCase());
    const cpp = read(`src/server/service/${base}_service.cpp`);
    const hpp = read(`include/server/service/${base}_service.hpp`);
    const getType = /parseParameters<engine::api::(\w+)>/.exec(cpp);
    if (!getType) die(`cannot find the parameter type of ${cls}`);
    const jsonType = /parseJSONParameters<engine::api::(\w+)>/.exec(cpp);
    const version = /GetVersion\(\)[^{]*\{\s*return\s+(\d+);/.exec(hpp);
    if (!version) die(`cannot find the version of ${cls}`);
    services.push({ name, cls, version: Number(version[1]), getType: getType[1], jsonType: jsonType && jsonType[1] });
  }
  for (const file of listFiles('src/server/service')) {
    const cls = /(\w+Service)::RunQuery\(/.exec(read(file))?.[1];
    if (cls && !services.some((s) => s.cls === cls)) die(`${file}: cannot find the registration of ${cls} in src/server/service_handler.cpp`);
  }
  if (!services.length) die('no services found in service_handler.cpp');
  return services;
}

function grammarRootFor(type) {
  const src = read('src/server/api/parameters_parser.cpp');
  const m = new RegExp(`parseParameters<engine::api::${type}>\\(\\s*iter,\\s*end,\\s*([\\w:]+)\\)`).exec(src);
  if (m) return lookup(m[1], 'osrm::server::api');
  const tile = new RegExp(`std::optional<engine::api::${type}>[\\s\\S]*?x3::parse\\(iter,\\s*end,\\s*(\\w+),`).exec(src);
  if (tile) return { tile: lookup(tile[1], 'osrm::server::api') };
  return die(`cannot find the grammar used for ${type}`);
}

function loadRoutedOptions() {
  const src = stripComments(read('src/tools/routed.cpp'));
  const options = new Map();
  const re = /\(\s*"([\w-]+)(?:,\w)?"\s*,\s*(?:boost::program_options::)?value<([^>]+(?:<[^>]*>)?)>\(([^)]*)\)((?:\s*->\s*\w+\((?:[^()]|\([^()]*\))*\))*)\s*,\s*((?:"(?:\\.|[^"\\])*"\s*)+)\)/g;
  for (const m of src.matchAll(re)) {
    const def = /->\s*default_value\(([^,)]+)/.exec(m[4]);
    let value = def ? def[1].trim() : undefined;
    if (value !== undefined) {
      if (/^-?\d+(\.\d+)?$/.test(value)) value = Number(value);
      else if (/^"/.test(value)) value = JSON.parse(value);
      else if (value === 'true' || value === 'false') value = value === 'true';
      else if (isLimitFlag(m[1])) die(`src/tools/routed.cpp: the default of --${m[1]} is not a literal: ${value}`);
    }
    const help = [...m[5].matchAll(/"((?:\\.|[^"\\])*)"/g)].map((h) => unescapeCpp(h[1])).join('');
    options.set(m[1], { type: m[2], default: value, help });
  }
  for (const m of src.matchAll(/\(\s*"([\w-]+)(?:,\w)?"\s*,\s*(?:\w+::)*value\s*</g)) {
    if (!options.has(m[1])) die(`src/tools/routed.cpp: cannot read the option --${m[1]}; its help must be a string literal`);
  }
  if (!options.has('port')) die('cannot parse program options in src/tools/routed.cpp');
  return options;
}

const isLimitFlag = (flag) => /^max-|^default-radius$/.test(flag);

// ---------------------------------------------------------------------------------------------
// Spec assembly
// ---------------------------------------------------------------------------------------------

function buildModel() {
  for (const file of listFiles('include/server/api').filter((f) => f.endsWith('_grammar.hpp'))) loadGrammarFile(file);
  loadGrammarFile('src/server/api/url_parser.cpp');
  const jsonParser = loadJsonParser('src/server/api/json_parameters_parser.cpp');
  const services = loadServices();
  const options = memberOptions();
  for (const svc of services) {
    const root = grammarRootFor(svc.getType);
    if (root.tile) {
      const tile = resolve(declAst(root.tile), root.tile.ns);
      const adapt = /BOOST_FUSION_ADAPT_STRUCT\(\s*osrm::engine::api::TileParameters\s*,([^)]*)\)/.exec(read(root.tile.file));
      // zoom limits from TileParameters::IsValid
      const zoom = /\bz\s*<\s*(\d+)\s*&&\s*z\s*>=\s*(\d+)\s*;/.exec(stripComments(read('include/engine/api/tile_parameters.hpp')));
      if (!zoom) die('cannot find the zoom limits in TileParameters::IsValid');
      const z = { minimum: Number(zoom[2]), maximum: Number(zoom[1]) - 1 };
      // the largest x and y at the highest zoom level
      const column = { minimum: 0, maximum: 2 ** z.maximum - 1 };
      svc.tile = { node: tile, fields: adapt[1].split(',').map((s) => s.trim()), ranges: { x: column, y: column, z } };
      continue;
    }
    svc.get = analyzeRootRule(root);
    if (!svc.jsonType && jsonParser.specializations.has(svc.getType)) die(`${svc.cls} has a JSON parser, but no call of parseJSONParameters<engine::api::${svc.getType}> was found`);
    if (svc.jsonType) {
      const spec = jsonParser.specializations.get(svc.jsonType);
      if (!spec) die(`${svc.cls} calls parseJSONParameters<${svc.jsonType}> but there is no specialization`);
      svc.json = jsonKeys(jsonParser, spec.body);
    }
    svc.rules = rulesFor(svc, options);
  }
  const profile = resolve({ t: 'ref', name: 'profile' }, '');
  return { services, profile, routed: loadRoutedOptions(), errorCodes: loadErrorCodes() };
}

// ---------------------------------------------------------------------------------------------
// Validation rules: IsValid() of the parameter classes
// ---------------------------------------------------------------------------------------------

// Splits at a top-level operator, ignoring brackets.
function splitTop(text, operator) {
  const parts = [];
  let start = 0;
  for (let i = 0; i < text.length; i++) {
    if ('([{'.includes(text[i])) i = matchBracket(text, i) - 1;
    else if (text.startsWith(operator, i)) {
      parts.push(text.slice(start, i));
      start = i + operator.length;
      i = start - 1;
    }
  }
  return [...parts, text.slice(start)].map((p) => {
    let part = p.trim();
    while (part.startsWith('(') && matchBracket(part, 0) === part.length) part = part.slice(1, -1).trim();
    return part;
  });
}

// The body of an IsValid() method with comments removed and whitespace collapsed.
function isValidBody(file, pattern = /bool IsValid\(\) const\s*\{/) {
  const src = stripComments(read(file));
  const m = pattern.exec(src);
  if (!m) return die(`${file}: cannot find IsValid()`);
  const open = m.index + m[0].length - 1;
  return src.slice(open + 1, matchBracket(src, open) - 1).replace(/\s+/g, ' ').trim();
}

const boundsFor = (operator, value) => ({ '>=': { minimum: value }, '<=': { maximum: value }, '>': { exclusiveMinimum: value } })[operator];

// Bounds of the members of a small struct such as Bearing, in declaration order.
function structBounds(type) {
  const file = `include/engine/${type.toLowerCase()}.hpp`;
  const m = /return ([^;]*);/.exec(isValidBody(file));
  const members = [...stripComments(read(file)).matchAll(/^\s*(?:short|int|unsigned|double)\s+(\w+);/gm)].map((d) => d[1]);
  const bounds = Object.fromEntries(members.map((name) => [name, {}]));
  for (const rule of m ? splitTop(m[1], '&&') : []) {
    const r = /^(\w+) (>=|<=) (-?\d+)$/.exec(rule);
    if (!r || !bounds[r[1]]) die(`${file}: IsValid() rule not understood: ${rule}`);
    Object.assign(bounds[r[1]], boundsFor(r[2], Number(r[3])));
  }
  return members.map((name) => bounds[name]);
}

// Longitude and latitude bounds from Coordinate::IsValid(), which every service checks.
function coordinateBounds() {
  const file = 'src/util/coordinate.cpp';
  const m = /^return !\((.*)\);$/.exec(isValidBody(file, /bool Coordinate::IsValid\(\) const\s*\{/));
  const bounds = { lon: {}, lat: {} };
  for (const rule of m ? splitTop(m[1], '||') : ['']) {
    const r = /^(lat|lon) ([<>]) Fixed(?:Latitude|Longitude)\{static_cast<std::int32_t>\((-?\d+) \* COORDINATE_PRECISION\)\}$/.exec(rule);
    if (!r) die(`${file}: IsValid() rule not understood: ${rule}`);
    bounds[r[1]][r[2] === '<' ? 'minimum' : 'maximum'] = Number(r[3]);
  }
  return [{ minimum: bounds.lon.minimum, maximum: bounds.lon.maximum }, { minimum: bounds.lat.minimum, maximum: bounds.lat.maximum }];
}

// Maps the members of the parameter classes to the options that set them, from the grammars.
function memberOptions() {
  const options = new Map([['coordinates', 'coordinates']]);
  for (const decl of decls.values()) {
    if (decl.kind !== 'expr') continue;
    const option = /x3::lit\("(\w+)="\)/.exec(decl.text);
    const member =
      /get<params_tag>\(ctx\)\.get\(\)\.(\w+)\s*=/.exec(decl.text) || /\bparams\.(\w+)\.(?:push_back|emplace_back)\(/.exec(decl.text);
    if (option && member) options.set(member[1], option[1]);
  }
  return options;
}

// Reads the rules that IsValid() of a parameter class and its bases checks:
//   constraints    option -> { minimum, maximum, exclusiveMinimum, minItems, elements }
//   perCoordinate  options that need one element per coordinate
// Fails on any rule it does not understand, so that a new one cannot be missing from the spec.
function loadRules(type, options) {
  const base = type.replace(/Parameters$/, '');
  const file = `include/engine/api/${base.toLowerCase()}_parameters.hpp`;
  const rules = { constraints: new Map(), perCoordinate: new Set() };
  const unknown = (rule) => die(`${file}: IsValid() rule not understood: ${rule}`);
  const option = (member, rule) => options.get(member) || unknown(rule);
  const constrain = (member, constraint, rule) => {
    const name = option(member, rule);
    rules.constraints.set(name, { ...rules.constraints.get(name), ...constraint });
  };
  const aliases = new Set();
  const RANGE_PREDICATE = /^\[this\]\(const std::size_t (\w+)\) \{ return \1 >= coordinates\.size\(\); \}$/;

  // a condition that has to hold
  const require = (rule) => {
    let m;
    if (aliases.has(rule)) return;
    if ((m = /^(\w+Parameters)::IsValid\(\)$/.exec(rule))) {
      const inherited = loadRules(m[1], options);
      for (const [name, c] of inherited.constraints) rules.constraints.set(name, { ...c, ...rules.constraints.get(name) });
      for (const name of inherited.perCoordinate) rules.perCoordinate.add(name);
    } else if ((m = /^(\w+)\.empty\(\) \|\| \1\.size\(\) == coordinates\.size\(\)$/.exec(rule))) {
      rules.perCoordinate.add(option(m[1], rule));
    } else if ((m = /^coordinates\.size\(\) >= (\d+)$/.exec(rule))) {
      constrain('coordinates', { minItems: Number(m[1]) }, rule);
    } else if ((m = /^(\w+) (>=|<=|>) (-?\d+)$/.exec(rule))) {
      constrain(m[1], boundsFor(m[2], Number(m[3])), rule);
    } else if (
      (m = /^std::all_of\((\w+)\.begin\(\), \1\.end\(\), \[\]\(const std::optional<(\w+)> &(\w+)\) \{ if \(\3\) \{ return \3->IsValid\(\); \} return true; \}\)$/.exec(rule))
    ) {
      constrain(m[1], { elements: structBounds(m[2]) }, rule);
    } else if ((m = /^std::all_of\((\w+)\.begin\(\), \1\.end\(\), \[this\]\(const auto &(\w+)\) \{ return \2 < coordinates\.size\(\); \}\)$/.exec(rule))) {
      option(m[1], rule); // indices relate two parameters: described in the text, tested in buildCases()
    } else unknown(rule);
  };
  // a condition that makes the request invalid
  const reject = (rule) => {
    let m;
    if ((m = /^!(\w+Parameters::IsValid\(\))$/.exec(rule))) require(m[1]);
    else if ((m = /^coordinates\.size\(\) < (\d+)$/.exec(rule))) require(`coordinates.size() >= ${m[1]}`);
    else if ((m = /^(\w+) (<=|<) (-?\d+)$/.exec(rule))) require(`${m[1]} ${m[2] === '<' ? '>=' : '>'} ${m[3]}`);
    else if ((m = /^std::any_of\(begin\((\w+)\), end\(\1\), (\w+)\)$/.exec(rule)) && aliases.has(m[2])) option(m[1], rule);
    else unknown(rule);
  };

  const body = isValidBody(file);
  for (let pos = 0; pos < body.length; ) {
    const end = statementEnd(body, pos);
    const statement = body.slice(pos, end).trim();
    pos = end + 1;
    while (body[pos] === ' ') pos++;
    let m;
    if (statement === 'return true') continue;
    if ((m = /^const auto (\w+) = (.*)$/.exec(statement))) {
      if (!RANGE_PREDICATE.test(m[2])) splitTop(m[2], '&&').forEach(require);
      aliases.add(m[1]);
    } else if ((m = /^return (.*)$/.exec(statement))) splitTop(m[1], '&&').forEach(require);
    else if ((m = /^if \((.*)\) return false$/.exec(statement))) splitTop(m[1], '||').forEach(reject);
    else unknown(statement);
  }
  return rules;
}

function rulesFor(svc, options) {
  const rules = loadRules(svc.getType, options);
  if (svc.jsonType && svc.jsonType !== svc.getType) die(`${svc.cls} parses GET and POST into different types`);
  // without a rule in IsValid(), the engine still rejects an empty list
  rules.constraints.set('coordinates', { minItems: 1, ...rules.constraints.get('coordinates'), elements: coordinateBounds() });
  for (const name of rules.constraints.keys()) {
    if (name !== 'coordinates' && !svc.get.params.has(name) && !svc.json?.has(name)) die(`${svc.name}: IsValid() checks '${name}', which is not an option`);
  }
  return rules;
}

// Error codes of the server and the engine, for the description of `code`.
function loadErrorCodes() {
  const codes = new Set();
  for (const file of ['include/server', 'src/server', 'include/engine', 'src/engine'].flatMap(listFiles)) {
    const src = stripComments(read(file));
    // Error("X", ...), values["code"] = "X", emplace("code", "X") and a literal {\"code\": \"X\"}
    for (const m of src.matchAll(/(?:\bError\(\s*|\["code"\]\s*=\s*|emplace\("code",\s*)"([A-Z]\w+)"|\\"code\\":\s*\\"([A-Z]\w+)\\"/g)) codes.add(m[1] || m[2]);
  }
  codes.delete('Ok');
  if (!codes.size) die('cannot find any error codes');
  return [...codes].sort();
}

function sortObject(obj) {
  return Object.fromEntries(Object.entries(obj).sort(([a], [b]) => (a < b ? -1 : a > b ? 1 : 0)));
}

function deepEqual(a, b) {
  return JSON.stringify(a) === JSON.stringify(b);
}

function checkDescriptions(model, desc) {
  const serviceNames = model.services.map((s) => s.name);
  const codeParams = new Map(); // name -> { get: Set(service), post: Set(service) }
  const note = (name, method, service) => {
    if (!codeParams.has(name)) codeParams.set(name, { get: new Set(), post: new Set() });
    codeParams.get(name)[method].add(service);
  };
  for (const svc of model.services) {
    if (svc.get) for (const name of svc.get.params.keys()) note(name, 'get', svc.name);
    if (svc.json) for (const name of svc.json.keys()) if (name !== 'coordinates') note(name, 'post', svc.name);
  }

  for (const name of serviceNames) {
    if (!desc.services?.[name]) fail(`${DESCRIPTIONS_FILE}: service '${name}' has no entry under services`);
  }
  for (const name of Object.keys(desc.services || {})) {
    if (!serviceNames.includes(name)) fail(`${DESCRIPTIONS_FILE}: stale service '${name}'`);
  }
  for (const svc of model.services) {
    const d = desc.services?.[svc.name];
    if (!d) continue;
    if (!d.summary || !d.description) fail(`${DESCRIPTIONS_FILE}: service '${svc.name}' needs summary and description`);
    if (svc.tile) continue;
    if (!d.example?.get) fail(`${DESCRIPTIONS_FILE}: service '${svc.name}' needs example.get`);
    if (svc.json && !d.example?.post) fail(`${DESCRIPTIONS_FILE}: service '${svc.name}' needs example.post`);
    if (!svc.json && d.example?.post) fail(`${DESCRIPTIONS_FILE}: stale example.post for '${svc.name}' (no JSON POST support)`);
  }

  for (const [name, methods] of [...codeParams].sort()) {
    const d = desc.parameters?.[name];
    if (!d) {
      fail(`${DESCRIPTIONS_FILE}: parameter '${name}' (${[...new Set([...methods.get, ...methods.post])].join(', ')}) has no description`);
      continue;
    }
    if (!d.description) fail(`${DESCRIPTIONS_FILE}: parameter '${name}' has no description`);
    for (const method of ['get', 'post']) {
      const used = methods[method].size > 0;
      const example = d.example?.[method];
      if (used && example === undefined) fail(`${DESCRIPTIONS_FILE}: parameter '${name}' needs example.${method}`);
      if (!used && example !== undefined) fail(`${DESCRIPTIONS_FILE}: stale example.${method} for '${name}'`);
    }
  }
  const checkKeys = (where, entry, allowed) => {
    for (const key of Object.keys(entry || {})) if (!allowed.includes(key)) fail(`${DESCRIPTIONS_FILE}: unknown key '${key}' in ${where}`);
  };
  const checkEntry = (where, entry) => {
    checkKeys(where, entry, ['description', 'default', 'example']);
    for (const key of ['default', 'example']) {
      const value = entry?.[key];
      if (value && typeof value === 'object' && !Array.isArray(value)) checkKeys(`${where}.${key}`, value, ['get', 'post']);
    }
  };
  for (const [name, entry] of Object.entries(desc.parameters || {})) checkEntry(name, entry);
  for (const [svcName, params] of Object.entries(desc.overrides || {})) {
    for (const [name, entry] of Object.entries(params)) checkEntry(`${svcName}.${name}`, entry);
  }
  const tile = model.services.find((s) => s.tile);
  checkKeys('tile', desc.tile, [...tile.tile.fields, 'example']);
  for (const field of tile.tile.fields) if (!desc.tile?.[field]) fail(`${DESCRIPTIONS_FILE}: tile.${field} has no description`);
  checkKeys('path', desc.path, ['profile', 'coordinates']);
  for (const name of Object.keys(desc.parameters || {})) {
    if (!codeParams.has(name)) fail(`${DESCRIPTIONS_FILE}: stale parameter '${name}' (not accepted by any parser)`);
  }
  for (const [svcName, params] of Object.entries(desc.overrides || {})) {
    for (const name of Object.keys(params)) {
      const p = codeParams.get(name);
      if (!p || (!p.get.has(svcName) && !p.post.has(svcName))) fail(`${DESCRIPTIONS_FILE}: stale override ${svcName}.${name}`);
    }
  }

  // limits
  for (const [flag, targets] of Object.entries(desc.limits || {})) {
    if (!model.routed.has(flag)) {
      fail(`${DESCRIPTIONS_FILE}: limit '${flag}' is not an osrm-routed option`);
      continue;
    }
    for (const t of targets) {
      if (t.operation) {
        if (!['get', 'post'].includes(t.operation)) fail(`${DESCRIPTIONS_FILE}: limit '${flag}' has unknown operation ${t.operation}`);
        continue;
      }
      const svc = model.services.find((s) => s.name === t.service);
      const known = svc && (t.parameter === 'coordinates' || svc.get?.params.has(t.parameter) || svc.json?.has(t.parameter));
      if (!known) fail(`${DESCRIPTIONS_FILE}: limit '${flag}' targets unknown ${t.service}.${t.parameter}`);
    }
  }
  for (const flag of model.routed.keys()) {
    if (isLimitFlag(flag) && !desc.limits?.[flag]) fail(`${DESCRIPTIONS_FILE}: osrm-routed limit --${flag} is not mapped under limits`);
  }
}

function limitsFor(model, desc, match) {
  const out = [];
  for (const [flag, targets] of Object.entries(desc.limits || {})) {
    const opt = model.routed.get(flag);
    if (!opt) continue;
    for (const t of targets) {
      if (match(t)) out.push({ flag: `--${flag}`, default: opt.default, description: opt.help, ...(t.note ? { note: t.note } : {}) });
    }
  }
  return out;
}

// Appends the limits to the prose: most viewers, Redoc included, hide x- extensions by default.
function describeWithLimits(description, limits) {
  const lines = limits.map(({ flag, default: value, description: help, note }) => {
    // sentinel defaults (0, -1) are explained by the option's own help text
    const shown = /Default:/.test(help) ? '' : ` (default \`${value}\`)`;
    return `Server option \`${flag}\`${shown}: ${help.replace(/\.?$/, '.')}${note ? ` ${note}` : ''}`;
  });
  return [description.trim(), ...lines].join('\n\n');
}

// The coordinate rules in words: a pattern or a polyline string cannot express all of them.
function coordinateRules(svc) {
  const { minItems, elements } = svc.rules.constraints.get('coordinates');
  const [lon, lat] = elements.map((e) => `${e.minimum}..${e.maximum}`);
  return `At least ${minItems} coordinate${minItems > 1 ? 's are' : ' is'} needed, with longitudes in ${lon} and latitudes in ${lat}.`;
}

// Ranges of tuple elements for use in the text, e.g. "bearings[0]" -> "0..360".
function elementRanges(model) {
  const ranges = new Map();
  for (const svc of model.services) {
    for (const [name, { elements = [] }] of svc.rules?.constraints || []) {
      elements.forEach((e, i) => ranges.set(`${name}[${i}]`, `${e.minimum}..${e.maximum}`));
    }
  }
  return ranges;
}

function describe(desc, svcName, name) {
  const base = desc.parameters[name];
  const override = desc.overrides?.[svcName]?.[name] || {};
  return { ...base, ...override };
}

// Whether a value satisfies the subset of JSON schema that this generator emits.
function matchesSchema(schema, value) {
  if (schema.anyOf) return schema.anyOf.some((s) => matchesSchema(s, value));
  if (schema.enum && !schema.enum.includes(value)) return false;
  switch (schema.type) {
  case 'null':
    return value === null;
  case 'boolean':
    return typeof value === 'boolean';
  case 'integer':
  case 'number':
    return (
      typeof value === 'number' &&
      (schema.type === 'number' || Number.isInteger(value)) &&
      value >= (schema.minimum ?? -Infinity) &&
      value <= (schema.maximum ?? Infinity) &&
      value > (schema.exclusiveMinimum ?? -Infinity)
    );
  case 'string':
    return typeof value === 'string' && (!schema.pattern || new RegExp(schema.pattern).test(value));
  case 'array':
    return (
      Array.isArray(value) &&
      value.length >= (schema.minItems ?? 0) &&
      value.length <= (schema.maxItems ?? Infinity) &&
      value.every((v, i) => {
        const item = schema.prefixItems?.[i] ?? schema.items;
        return item !== false && matchesSchema(item, v);
      })
    );
  default:
    return die(`cannot validate a value of type ${schema.type}`);
  }
}

// The default for one method: `default` is a plain value, or { get, post } where the URL and the
// JSON body spell it differently (a missing method has no value that spells out the default).
function defaultFor(text, method, schema, where) {
  const value = text.default !== null && typeof text.default === 'object' ? text.default[method] : text.default;
  if (value === undefined) {
    // lists and free numbers can be without a default, a switch or a choice cannot
    if (variantsOf(schema).every((s) => s.type === 'boolean' || s.enum)) fail(`${DESCRIPTIONS_FILE}: ${where} needs a default`);
    return {};
  }
  if (!matchesSchema(schema, value)) fail(`${DESCRIPTIONS_FILE}: default ${JSON.stringify(value)} of ${where} does not match its schema`);
  return { default: value };
}

function buildSpec(model, desc) {
  const port = model.routed.get('port');
  const ip = model.routed.get('ip');
  const spec = {
    openapi: '3.1.0',
    info: {
      title: desc.info.title,
      version: desc.info.version,
      description: `${desc.info.description.trim()}\n\nThis document is generated from the osrm-routed sources by \`scripts/build_openapi.js\`.`,
      license: desc.info.license,
    },
    servers: [
      {
        url: 'http://{host}:{port}',
        description: `A local osrm-routed instance (defaults from \`osrm-routed --ip ${ip.default} --port ${port.default}\`).`,
        variables: { host: { default: 'localhost' }, port: { default: String(port.default) } },
      },
    ],
    // osrm-routed has no authentication
    security: [],
    tags: [],
    paths: {},
    components: { parameters: {}, schemas: {}, responses: {} },
  };

  spec.components.schemas.Error = {
    type: 'object',
    required: ['code'],
    properties: {
      code: { type: 'string', description: `Error code, one of ${model.errorCodes.map((c) => `\`${c}\``).join(', ')}. Newer servers may add codes.` },
      message: { type: 'string', description: 'Human readable description of the error.' },
    },
  };
  const flatbuffersContent = {
    'application/x-flatbuffers;schema=osrm.engine.api.fbresult': { schema: { type: 'string', contentMediaType: 'application/octet-stream' } },
  };
  const jsonError = { 'application/json': { schema: { $ref: '#/components/schemas/Error' } } };
  spec.components.responses.Error = {
    description:
      'The request was rejected. See `code` and `message`. A request for the `flatbuffers` format gets engine errors such as `NoSegment` as FlatBuffers; errors found while parsing the request are always JSON.',
    content: { ...jsonError, ...flatbuffersContent },
  };
  spec.components.responses.InternalError = { description: 'The server failed to process the request (code `InternalError`).', content: jsonError };
  spec.components.responses.JsonError = {
    description: 'The request was rejected. See `code` and `message`.',
    content: jsonError,
  };
  const okResponse = {
    description: 'Successful response. The response objects are documented in the HTTP API page; their schemas are not part of this specification yet.',
    content: {
      'application/json': { schema: { type: 'object', properties: { code: { const: 'Ok' } } } },
      ...flatbuffersContent,
    },
  };

  const profileParam = {
    name: 'profile',
    in: 'path',
    required: true,
    description: desc.path.profile.description.trim(),
    schema: { type: 'string', pattern: `^${toRegex(model.profile)}$` },
    example: desc.path.profile.example,
  };
  spec.components.parameters.profile = profileParam;

  // GET parameters: collect per name, dedupe identical definitions into components
  const variants = new Map(); // name -> [{ param, services: [] }]
  const addVariant = (name, param, svcName) => {
    if (!variants.has(name)) variants.set(name, []);
    const list = variants.get(name);
    const hit = list.find((v) => deepEqual(v.param, param));
    if (hit) hit.services.push(svcName);
    else list.push({ param, services: [svcName] });
    return list;
  };
  const pending = [];

  for (const svc of model.services) {
    const d = desc.services[svc.name];
    spec.tags.push({ name: svc.name, description: d.description.trim() });
    const prefix = `/${svc.name}/v${svc.version}/{profile}`;

    if (svc.tile) {
      let template = '';
      const params = [];
      let field = 0;
      for (const item of svc.tile.node.items) {
        if (item.t === 'lit') template += item.s;
        else if (item.t === 'prim') {
          const name = svc.tile.fields[field++];
          template += `{${name}}`;
          params.push({ name, in: 'path', required: true, description: desc.tile[name], schema: { ...valueSchema(item), ...svc.tile.ranges[name] }, example: desc.tile.example[name] });
        } else die('unexpected tile grammar element');
      }
      spec.paths[`${prefix}/${template}`] = {
        get: {
          tags: [svc.name],
          operationId: `${svc.name}Get`,
          summary: d.summary,
          description: d.description.trim(),
          parameters: [{ $ref: '#/components/parameters/profile' }, ...params],
          responses: {
            200: { description: 'A Mapbox Vector Tile (protobuf).', content: { 'application/x-protobuf': { schema: { type: 'string', contentMediaType: 'application/octet-stream' } } } },
            400: { $ref: '#/components/responses/JsonError' },
            500: { $ref: '#/components/responses/InternalError' },
          },
        },
      };
      continue;
    }

    // coordinates path parameter (with the optional format suffix)
    const coordLimits = limitsFor(model, desc, (t) => t.service === svc.name && t.parameter === 'coordinates');
    const formatKeys = svc.get.format.t === 'opt' && svc.get.format.x.t === 'symbols' ? svc.get.format.x.keys : die('unexpected format rule');
    const coordinatesParam = {
      name: 'coordinates',
      in: 'path',
      required: true,
      description: describeWithLimits(
        `${desc.path.coordinates.description.trim()}\n\n${coordinateRules(svc)}\n\nThe value may end in one of ${formatKeys.map((k) => `\`${k}\``).join(', ')} to select the response format (default \`.json\`).`,
        coordLimits,
      ),
      schema: { type: 'string', pattern: `^${toRegex(svc.get.coordinates)}${toRegex(svc.get.format)}$`, 'x-osrm-format-suffix': formatKeys },
      examples: Object.fromEntries(Object.entries(desc.path.coordinates.examples).map(([k, v]) => [k, { value: v }])),
      ...(coordLimits.length ? { 'x-osrm-config': coordLimits } : {}),
    };

    const refs = [];
    for (const [name, node] of [...svc.get.params].sort(([a], [b]) => (a < b ? -1 : 1))) {
      const text = describe(desc, svc.name, name);
      const limits = limitsFor(model, desc, (t) => t.service === svc.name && t.parameter === name);
      const param = {
        name,
        in: 'query',
        required: false,
        description: describeWithLimits(text.description, limits),
        schema: valueSchema(node),
        example: typedExample(valueSchema(node), text.example.get),
        ...(limits.length ? { 'x-osrm-config': limits } : {}),
      };
      param.schema = { ...param.schema, ...defaultFor(text, 'get', param.schema, `${svc.name}.${name} (get)`) };
      addVariant(name, param, svc.name);
      refs.push(name);
    }
    pending.push({ svc, refs, coordinatesParam });

    const getExample = d.example.get;
    const getLimits = limitsFor(model, desc, (t) => t.operation === 'get');
    spec.paths[`${prefix}/{coordinates}`] = {
      get: {
        tags: [svc.name],
        operationId: `${svc.name}Get`,
        summary: d.summary,
        description: describeWithLimits(
          `${d.description.trim()}\n\nExample: \`GET ${prefix.replace('{profile}', desc.path.profile.example)}/${getExample}\``,
          getLimits,
        ),
        parameters: null, // filled below
        responses: { 200: okResponse, 400: { $ref: '#/components/responses/Error' }, 500: { $ref: '#/components/responses/InternalError' } },
        ...(getLimits.length ? { 'x-osrm-config': getLimits } : {}),
      },
    };

    if (svc.json) {
      const properties = {};
      const required = [];
      for (const [name, info] of [...svc.json].sort(([a], [b]) => (a < b ? -1 : 1))) {
        if (info.required) required.push(name);
        const text = name === 'coordinates' ? { description: `${desc.path.coordinates.post_description.trim()}\n\n${coordinateRules(svc)}` } : describe(desc, svc.name, name);
        const limits = limitsFor(model, desc, (t) => t.service === svc.name && t.parameter === name);
        properties[name] = {
          ...info.schema,
          description: describeWithLimits(text.description, limits),
          ...defaultFor(text, 'post', info.schema, `${svc.name}.${name} (post)`),
          examples: name === 'coordinates' ? [d.example.post.coordinates, desc.path.coordinates.examples.polyline] : [text.example.post],
          ...(limits.length ? { 'x-osrm-config': limits } : {}),
        };
      }
      const schemaName = `${svc.name[0].toUpperCase()}${svc.name.slice(1)}Request`;
      spec.components.schemas[schemaName] = { type: 'object', required, properties, examples: [d.example.post] };
      const postLimits = limitsFor(model, desc, (t) => t.operation === 'post');
      spec.paths[prefix] = {
        post: {
          tags: [svc.name],
          operationId: `${svc.name}Post`,
          summary: `${d.summary} (JSON body)`,
          description: describeWithLimits(
            `${d.description.trim()}\n\nThe URL carries only the service, version and profile (a trailing \`/\` is allowed); coordinates and options go in a JSON body.`,
            postLimits,
          ),
          parameters: [{ $ref: '#/components/parameters/profile' }],
          requestBody: { required: true, content: { 'application/json': { schema: { $ref: `#/components/schemas/${schemaName}` } } } },
          responses: {
            200: okResponse,
            400: { $ref: '#/components/responses/Error' },
            415: { description: 'The `Content-Type` is not `application/json`.', content: { 'application/json': { schema: { $ref: '#/components/schemas/Error' } } } },
            500: { $ref: '#/components/responses/InternalError' },
          },
          ...(postLimits.length ? { 'x-osrm-config': postLimits } : {}),
        },
      };
    }
  }

  // component names: plain name when all services share one definition, otherwise suffixed
  const componentName = (name, variant, list) => (list.length === 1 ? name : `${name}.${variant.services.join('-')}`);
  for (const [name, list] of [...variants].sort(([a], [b]) => (a < b ? -1 : 1))) {
    for (const v of list) spec.components.parameters[componentName(name, v, list)] = v.param;
  }
  for (const { svc, refs, coordinatesParam } of pending) {
    const ref = (name) => {
      const list = variants.get(name);
      const v = list.find((x) => x.services.includes(svc.name));
      return { $ref: `#/components/parameters/${componentName(name, v, list)}` };
    };
    spec.paths[`/${svc.name}/v${svc.version}/{profile}/{coordinates}`].get.parameters = [
      { $ref: '#/components/parameters/profile' },
      coordinatesParam,
      ...refs.map(ref),
    ];
  }
  spec.components.parameters = sortObject(spec.components.parameters);
  spec.components.schemas = sortObject(spec.components.schemas);
  return spec;
}

// ---------------------------------------------------------------------------------------------
// Parser test cases (derived from the spec)
// ---------------------------------------------------------------------------------------------

// Values a schema documents, as GET strings: enum members, booleans and list items.
function documentedValues(schema) {
  const out = [];
  if (schema.enum) out.push(...schema.enum.map(String));
  if (schema.type === 'boolean') out.push('true', 'false');
  if (schema['x-osrm-list']) out.push(...documentedValues(schema['x-osrm-list'].items));
  for (const s of schema.anyOf || []) out.push(...documentedValues(s));
  return [...new Set(out)];
}

// A schema is closed if it has no free-form strings, so an unknown word must be rejected.
function isClosed(schema) {
  if (schema.anyOf) return schema.anyOf.every(isClosed);
  if (schema['x-osrm-list']) return isClosed(schema['x-osrm-list'].items);
  if (schema.type === 'string') return Boolean(schema.enum);
  if (schema.type === 'array') return (schema.prefixItems || [schema.items]).every(isClosed);
  return ['boolean', 'integer', 'number', 'null'].includes(schema.type);
}

// JSON values a schema documents: enum members, booleans, arrays of a documented item.
function documentedJsonValues(schema) {
  const out = [];
  if (schema.enum) out.push(...schema.enum);
  if (schema.type === 'boolean') out.push(true, false);
  if (schema.type === 'array' && !schema.minItems) for (const v of documentedJsonValues(schema.items)) out.push([v]);
  for (const s of schema.anyOf || []) out.push(...documentedJsonValues(s));
  return out;
}

const variantsOf = (schema) => (schema.anyOf ? schema.anyOf.flatMap(variantsOf) : [schema]);

// The schema of the numbers in an option: the option itself, or the items of a list of numbers.
function numberSchema(schema) {
  for (const s of variantsOf(schema)) {
    if (s.type === 'integer' || s.type === 'number') return { schema: s, list: false };
    const items = s['x-osrm-list']?.items || (s.type === 'array' && s.items);
    if (items && ['integer', 'number'].includes(items.type)) return { schema: items, list: true };
  }
  return null;
}

// [value, expectation] pairs on both sides of each bound of a number schema.
function boundaryNumbers(schema) {
  const out = [];
  if (schema.exclusiveMinimum !== undefined) out.push([schema.exclusiveMinimum + 0.001, 'valid'], [schema.exclusiveMinimum, 'rejected']);
  if (schema.minimum !== undefined) out.push([schema.minimum, 'valid'], [schema.minimum - 1, 'rejected']);
  if (schema.maximum !== undefined) out.push([schema.maximum, 'valid'], [schema.maximum + 1, 'rejected']);
  return out;
}

// [tuple, expectation] pairs that put each element of a tuple on both sides of its bounds.
function boundaryTuples(elements) {
  return elements.flatMap((element, i) =>
    boundaryNumbers(element).map(([value, expect]) => [elements.map((e, k) => (k === i ? value : e.minimum)), expect]),
  );
}

const CASE_COORDINATES = [[13.38886, 52.517037], [13.397634, 52.529407], [13.428555, 52.523219], [13.418555, 52.523215]];

// Requests with the expected outcome:
//   valid      parses and passes validation
//   unparsable rejected by the parser
//   rejected   rejected by the parser or by validation
//   default    valid, and gives the same parameters as `omitted`, the request without the option
// Every request is complete: coordinates, per-coordinate lists and indices fit together. Rules that
// combine options (e.g. skip_unreachable with continue_straight) are checked by the engine, not here.
function buildCases(spec, model, desc) {
  const cases = [];
  const resolveRef = (p) => (p.$ref ? spec.components.parameters[p.$ref.split('/').pop()] : p);

  // The spec must agree with each expectation, except for rules that relate two parameters.
  const checkAgainstSpec = (c, matches, crossField) => {
    if (!crossField && matches !== (c.expect === 'valid' || c.expect === 'default')) {
      fail(`${SPEC_FILE}: the schema ${matches ? 'accepts' : 'rejects'} the ${c.expect} case ${c.service} ${c.method} ${c.input}`);
    }
  };

  // How many coordinates a request with these elements of an option needs.
  const coordinateCount = (svc, name, isIndexList, items) => {
    if (svc.rules.perCoordinate.has(name)) return items.length;
    return isIndexList ? Math.max(2, ...items.filter((v) => /^\d+$/.test(v)).map((v) => Number(v) + 1)) : 2;
  };

  for (const svc of model.services) {
    const service = svc.name;
    const prefix = `/${service}/v${svc.version}/{profile}`;

    if (svc.tile) {
      const [path, item] = Object.entries(spec.paths).find(([p]) => p.startsWith(`${prefix}/`));
      const params = item.get.parameters.map(resolveRef).filter((p) => p.name !== 'profile');
      const add = (parameter, values, expect, crossField = false) => {
        const input = path.slice(prefix.length + 1).replace(/\{(\w+)\}/g, (_, name) => values[name]);
        const c = { service, method: 'get', parameter, input, expect };
        checkAgainstSpec(c, params.every((p) => matchesSchema(p.schema, values[p.name])), crossField);
        cases.push(c);
      };
      const { minimum, maximum } = svc.tile.ranges.z;
      add('(operation example)', Object.fromEntries(params.map((p) => [p.name, p.example])), 'valid');
      for (const z of [minimum, maximum]) add('z', { x: 0, y: 0, z }, 'valid');
      for (const z of [minimum - 1, maximum + 1]) add('z', { x: 0, y: 0, z }, 'rejected');
      for (const name of ['x', 'y']) {
        for (const z of [minimum, maximum]) {
          add(name, { x: 0, y: 0, z, [name]: 2 ** z - 1 }, 'valid');
          add(name, { x: 0, y: 0, z, [name]: 2 ** z }, 'rejected', z !== maximum);
        }
      }
      continue;
    }

    const coordinateRule = svc.rules.constraints.get('coordinates');
    const minCoordinates = coordinateRule.minItems;

    // GET
    {
      const item = spec.paths[`${prefix}/{coordinates}`];
      const params = new Map(item.get.parameters.map(resolveRef).map((p) => [p.name, p]));
      const add = (parameter, path, query, expect, { crossField = false, omitted } = {}) => {
        const input = path + (query ? `?${query}` : '');
        const c = { service, method: 'get', parameter, input, expect, ...(omitted ? { omitted } : {}) };
        const matches =
          matchesSchema(params.get('coordinates').schema, path) &&
          (query ? query.split('&') : []).every((q) => {
            const at = q.indexOf('=');
            const schema = params.get(q.slice(0, at))?.schema;
            if (!schema) fail(`${DESCRIPTIONS_FILE}: the example of '${service}' uses the unknown option '${q.slice(0, at)}'`);
            return !schema || matchesSchema(schema, typedExample(schema, q.slice(at + 1)));
          });
        checkAgainstSpec(c, matches, crossField);
        cases.push(c);
      };
      const coordinates = (n) => CASE_COORDINATES.slice(0, n).map((c) => c.join(',')).join(';');

      const [examplePath, exampleQuery = ''] = desc.services[service].example.get.split('?');
      add('(operation example)', examplePath, exampleQuery, 'valid');
      const { schema: pathSchema, examples } = params.get('coordinates');
      for (const { value } of Object.values(examples)) {
        add('coordinates', value, '', 'valid');
        for (const suffix of pathSchema['x-osrm-format-suffix']) add('format', `${value}${suffix}`, '', 'valid');
      }
      add('format', `${coordinates(2)}.json`, '', 'default', { omitted: coordinates(2) });
      add('coordinates', coordinates(minCoordinates), '', 'valid');
      if (minCoordinates > 1) add('coordinates', coordinates(minCoordinates - 1), '', 'rejected');
      // the pattern does not express the longitude and latitude ranges
      for (const [pair, expect] of boundaryTuples(coordinateRule.elements)) {
        add('coordinates', `${pair.join(',')};${coordinates(1)}`, '', expect, { crossField: expect === 'rejected' });
      }

      // the URL grammar refuses a leading +
      add('coordinates', `+1,+1;${coordinates(1)}`, '', 'unparsable');

      for (const [name, p] of params) {
        if (p.in !== 'query') continue;
        const list = p.schema['x-osrm-list'];
        const isIndexList = Boolean(numberSchema(p.schema)?.list || variantsOf(p.schema).some((s) => s['x-osrm-list']?.items.type === 'integer'));
        const separator = variantsOf(p.schema).find((s) => s['x-osrm-list'])?.['x-osrm-list'].separator;
        const addValue = (value, expect, options = {}) => {
          const n = coordinateCount(svc, name, isIndexList, separator ? value.split(separator) : [value]);
          add(name, coordinates(n), `${name}=${value}`, expect, expect === 'default' ? { ...options, omitted: coordinates(n) } : options);
        };
        // one element per coordinate, for two coordinates
        const spread = (value) => (svc.rules.perCoordinate.has(name) ? `${value}${list.separator}${value}` : value);

        addValue(String(p.example), 'valid');
        for (const v of documentedValues(p.schema)) addValue(spread(v), 'valid');
        if (p.schema.default !== undefined) addValue(String(p.schema.default), 'default');
        if (isClosed(p.schema)) addValue(spread(UNDOCUMENTED_VALUE), 'unparsable');
        if (numberSchema(p.schema) && (!isIndexList || svc.rules.perCoordinate.has(name))) {
          for (const [v, expect] of boundaryNumbers(numberSchema(p.schema).schema)) addValue(spread(String(v)), expect);
        }
        for (const [tuple, expect] of boundaryTuples(svc.rules.constraints.get(name)?.elements || [])) addValue(spread(tuple.join(',')), expect);
        // spellings of a number that only the description rules out
        const isNumber = variantsOf(p.schema).some((s) => ['integer', 'number'].includes(s.type));
        if (svc.rules.constraints.get(name)?.elements) addValue(spread('+1,+1'), 'unparsable');
        else if (numberSchema(p.schema)) addValue(spread('+1'), 'unparsable', { crossField: isNumber });
        if (variantsOf(p.schema).some((s) => s.type === 'number')) addValue('1e-05', 'unparsable', { crossField: true });
        // rules that relate the option to the coordinates
        if (svc.rules.perCoordinate.has(name)) add(name, coordinates(3), `${name}=${p.example}`, 'rejected', { crossField: true });
        else if (isIndexList) add(name, coordinates(2), `${name}=2`, 'rejected', { crossField: true });
      }
    }

    // POST
    if (svc.json) {
      const post = spec.paths[prefix].post;
      const schema = spec.components.schemas[post.requestBody.content['application/json'].schema.$ref.split('/').pop()];
      const add = (parameter, body, expect, { crossField = false, omitted } = {}) => {
        const c = { service, method: 'post', parameter, input: JSON.stringify(body), expect, ...(omitted ? { omitted: JSON.stringify(omitted) } : {}) };
        const matches =
          schema.required.every((name) => name in body) &&
          Object.entries(body).every(([name, value]) => matchesSchema(schema.properties[name], value));
        checkAgainstSpec(c, matches, crossField);
        cases.push(c);
      };
      const coordinates = (n) => CASE_COORDINATES.slice(0, n);

      add('(operation example)', schema.examples[0], 'valid');
      for (const ex of schema.properties.coordinates.examples) add('coordinates', { coordinates: ex }, 'valid');
      add('coordinates', { coordinates: coordinates(minCoordinates) }, 'valid');
      add('coordinates', { coordinates: coordinates(minCoordinates - 1) }, 'rejected');
      add('coordinates', {}, 'unparsable');
      for (const [pair, expect] of boundaryTuples(coordinateRule.elements)) {
        add('coordinates', { coordinates: [pair, ...coordinates(1)] }, expect);
      }

      for (const [name, prop] of Object.entries(schema.properties)) {
        if (name === 'coordinates') continue;
        const numbers = numberSchema(prop);
        const isIndexList = Boolean(numbers?.list && numbers.schema.type === 'integer' && !svc.rules.perCoordinate.has(name));
        const addValue = (value, expect, options = {}) => {
          const n = coordinateCount(svc, name, isIndexList, Array.isArray(value) ? value : [value]);
          const body = { coordinates: coordinates(n) };
          add(name, { ...body, [name]: value }, expect, expect === 'default' ? { ...options, omitted: body } : options);
        };
        const spread = (value) => (svc.rules.perCoordinate.has(name) ? [value, value] : value);
        const items = svc.rules.perCoordinate.has(name) ? documentedJsonValues(prop).map(([v]) => v) : documentedJsonValues(prop);

        addValue(prop.examples[0], 'valid');
        for (const v of items) addValue(spread(v), 'valid');
        if (prop.default !== undefined) addValue(prop.default, 'default');
        if (isClosed(prop)) {
          const isArray = variantsOf(prop).some((s) => s.type === 'array') && !svc.rules.perCoordinate.has(name);
          addValue(isArray ? [UNDOCUMENTED_VALUE] : spread(UNDOCUMENTED_VALUE), 'unparsable');
        }
        if (numbers && !isIndexList) for (const [v, expect] of boundaryNumbers(numbers.schema)) addValue(spread(v), expect);
        for (const [tuple, expect] of boundaryTuples(svc.rules.constraints.get(name)?.elements || [])) addValue(spread(tuple), expect);
        if (svc.rules.perCoordinate.has(name)) add(name, { coordinates: coordinates(3), [name]: prop.examples[0] }, 'rejected', { crossField: true });
        else if (isIndexList) add(name, { coordinates: coordinates(2), [name]: [2] }, 'rejected', { crossField: true });
      }
    }
  }
  // stable order, no duplicates
  const seen = new Set();
  return cases.filter((c) => {
    const key = JSON.stringify(c);
    if (seen.has(key)) return false;
    seen.add(key);
    return true;
  });
}

// ---------------------------------------------------------------------------------------------
// Main
// ---------------------------------------------------------------------------------------------

function main() {
  // lint-staged appends the names of the staged files, which are ignored
  const unknown = process.argv.slice(2).filter((arg) => arg.startsWith('-') && arg !== '--check' && !arg.startsWith('--root='));
  if (unknown.length) {
    console.error(`error: unknown argument ${unknown.join(' ')}; use --check and --root=DIR`);
    process.exit(1);
  }
  const check = process.argv.includes('--check');
  let spec;
  let cases;
  try {
    const model = buildModel();
    const desc = fillConstants(YAML.parse(read(DESCRIPTIONS_FILE)), elementRanges(model));
    checkDescriptions(model, desc);
    checkDocumentedConstants();
    if (errors.length === 0) {
      applyConstraints(model);
      spec = buildSpec(model, desc);
      cases = buildCases(spec, model, desc);
    }
  } catch (e) {
    if (!(e instanceof ExtractionError)) throw e;
    fail(`extraction failed: ${e.message}\nThe grammar or parser uses a construct scripts/build_openapi.js does not understand yet; extend the generator.`);
  }

  if (errors.length === 0) {
    const header = `# Generated by scripts/build_openapi.js from the osrm-routed sources and ${DESCRIPTIONS_FILE}.\n# Do not edit by hand: run \`npm run openapi\`.\n`;
    const outputs = [
      [SPEC_FILE, header + YAML.stringify(spec, { lineWidth: 0, aliasDuplicateObjects: false, compat: 'yaml-1.1' })],
      [CASES_FILE, `${JSON.stringify({ generated_by: 'scripts/build_openapi.js', source: SPEC_FILE, cases }, null, 1)}\n`],
    ];
    for (const [file, content] of outputs) {
      if (check) {
        let current = null;
        try {
          current = read(file);
        } catch {
          // missing file
        }
        if (current !== content) fail(`${file} is out of date: run \`npm run openapi\` and commit the result`);
      } else {
        writeFileSync(join(ROOT, file), content);
      }
    }
  }

  if (errors.length) {
    for (const e of errors) console.error(`error: ${e}`);
    process.exit(1);
  }
  console.error(`${check ? 'checked' : 'wrote'} ${relative(ROOT, join(ROOT, SPEC_FILE))} and ${CASES_FILE} (${cases.length} parser cases)`);
}

main();
