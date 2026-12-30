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
// What comes from docs/openapi/descriptions.yaml: prose, examples and which limit applies where.
//
// It also writes unit_tests/fixtures/openapi_parameter_cases.json, which the server-tests use to feed
// every documented value through the real parsers.
//
// Usage:
//   node scripts/build_openapi.js           write the generated files
//   node scripts/build_openapi.js --check   fail if the committed files are out of date
// Both modes fail when a parameter has no description or the descriptions file has stale entries.

import { readFileSync, writeFileSync, readdirSync } from 'fs';
import { dirname, join, relative } from 'path';
import { fileURLToPath } from 'url';
import YAML from 'yaml';

const ROOT = join(dirname(fileURLToPath(import.meta.url)), '..');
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

const PRIMITIVES = {
  'x3::bool_': 'bool',
  'x3::uint_': 'uint',
  'x3::ushort_': 'uint',
  'x3::ulong_': 'uint',
  'x3::short_': 'int',
  'x3::int_': 'int',
  'x3::long_': 'int',
  'x3::double_': 'real',
  'x3::float_': 'real',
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
  const typed = /(?:inline\s+)?const\s+x3::(real|uint|int)_parser<[^;]*?>\s+(\w+)\s*\{\s*\}/g;
  for (let m; (m = typed.exec(src)); ) {
    const ns = namespaceAt(nsEvents, m.index);
    decls.set(`${ns}::${m[2]}`, { file, ns, name: m[2], kind: 'prim', prim: m[1] === 'real' ? 'real' : m[1] });
  }
}

function classifyDeclaration(text) {
  if (/^\[\]\s*\(\s*\)/.test(text) && text.includes('x3::symbols<')) {
    const addAt = text.indexOf('.add(');
    if (addAt < 0) die('symbol table without .add()');
    const chainEnd = statementEnd(text, addAt);
    const keys = [...text.slice(addAt, chainEnd).matchAll(/\(\s*"((?:\\.|[^"\\])*)"/g)].map((k) => unescapeCpp(k[1]));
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
      node = { t: 'prim', prim: PRIMITIVES[tk.v] };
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
  if (constantCache.has(short)) return constantCache.get(short);
  for (const file of listFiles('include')) {
    const m = new RegExp(`constexpr\\s+[\\w:]+\\s+${short}\\s*=\\s*(\\d+)\\s*;`).exec(read(file));
    if (m) {
      constantCache.set(short, Number(m[1]));
      return Number(m[1]);
    }
  }
  return die(`cannot resolve constant ${name}`);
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
    if (decl.kind !== 'expr') die(`${decl.file}: ${decl.name} is not a parser expression`);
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
    if (d.kind === 'prim') return { t: 'prim', prim: d.prim };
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
      uint: '[0-9]+',
      int: '[+-]?[0-9]+',
      real: '[+-]?(?:[0-9]+(?:\\.[0-9]*)?|\\.[0-9]+)',
    }[node.prim];
  case 'charset':
    return charClass(node.chars);
  case 'seq':
    return node.items.map(toRegex).join('');
  case 'alt':
    return `(?:${node.items.map(toRegex).join('|')})`;
  case 'list': {
    const item = toRegex(node.x);
    return `(?:${item})(?:${toRegex(node.sep)}(?:${item}))*`;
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
  } else if (/^[0-9]+$/.test(value) && variants.some((v) => v.type === 'integer' || v.type === 'number')) {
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
      uint: { type: 'integer', minimum: 0 },
      int: { type: 'integer' },
      real: { type: 'number' },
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

// Splits json_parameters_parser.cpp into functions: helpers (by name) and parseJSONParameters
// specializations (by parameter type).
function loadJsonParser(file) {
  const src = stripComments(read(file));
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
    if (r !== null) level(r).checks.add(m[2].slice(2));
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
    if (!helper || ['parseBaseParameters', 'parseRouteParameters', 'parseDocument', 'fail', 'failOpt'].includes(m[1])) continue;
    const r = receiver(m[3]);
    if (r === null) continue;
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
  if (has('Uint') || has('Uint64')) variants.push({ type: 'integer', minimum: 0 });
  else if (has('Int')) variants.push({ type: 'integer' });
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
  for (const callee of ['parseBaseParameters', 'parseRouteParameters']) {
    if (new RegExp(`\\b${callee}\\s*\\(`).test(body) && !seen.has(callee)) {
      seen.add(callee);
      for (const [k, v] of jsonKeys(jsonParser, jsonParser.helpers.get(callee).body, seen)) keys.set(k, v);
    }
  }
  const finds = [...body.matchAll(/FindMember\("((?:\\.|[^"\\])*)"\)/g)];
  finds.forEach((m, idx) => {
    const key = unescapeCpp(m[1]);
    // the code that inspects this member: up to the next FindMember (or the end of the function)
    const end = idx + 1 < finds.length ? finds[idx + 1].index : body.length;
    let fragment = body.slice(m.index, end);
    const blockStart = fragment.indexOf('{');
    if (blockStart >= 0 && /^FindMember\([^)]*\);\s*[\w>-]+\s*!=/.test(fragment)) {
      fragment = fragment.slice(0, matchBracket(fragment, blockStart));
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
  const handler = read('src/server/service_handler.cpp');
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
    }
    const help = [...m[5].matchAll(/"((?:\\.|[^"\\])*)"/g)].map((h) => unescapeCpp(h[1])).join('');
    options.set(m[1], { type: m[2], default: value, help });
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
  for (const svc of services) {
    const root = grammarRootFor(svc.getType);
    if (root.tile) {
      const tile = resolve(declAst(root.tile), root.tile.ns);
      const adapt = /BOOST_FUSION_ADAPT_STRUCT\(\s*osrm::engine::api::TileParameters\s*,([^)]*)\)/.exec(read(root.tile.file));
      // zoom limits from TileParameters::IsValid
      const zoom = /\bz\s*<\s*(\d+)\s*&&\s*z\s*>=\s*(\d+)\s*;/.exec(stripComments(read('include/engine/api/tile_parameters.hpp')));
      if (!zoom) die('cannot find the zoom limits in TileParameters::IsValid');
      svc.tile = {
        node: tile,
        fields: adapt[1].split(',').map((s) => s.trim()),
        ranges: { z: { minimum: Number(zoom[2]), maximum: Number(zoom[1]) - 1 } },
      };
      continue;
    }
    svc.get = analyzeRootRule(root);
    if (svc.jsonType) {
      const spec = jsonParser.specializations.get(svc.jsonType);
      if (!spec) die(`${svc.cls} calls parseJSONParameters<${svc.jsonType}> but there is no specialization`);
      svc.json = jsonKeys(jsonParser, spec.body);
    }
  }
  const profile = resolve({ t: 'ref', name: 'profile' }, '');
  return { services, profile, routed: loadRoutedOptions() };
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
    return typeof value === 'number' && (schema.type === 'number' || Number.isInteger(value)) && value >= (schema.minimum ?? -Infinity);
  case 'string':
    return typeof value === 'string' && (!schema.pattern || new RegExp(schema.pattern).test(value));
  case 'array':
    return Array.isArray(value) && value.every((v) => matchesSchema(schema.items, v));
  default:
    return die(`cannot validate a value of type ${schema.type}`);
  }
}

// The default for one method: `default` is a plain value, or { get, post } where the URL and the
// JSON body spell it differently (a missing method has no value that spells out the default).
function defaultFor(text, method, schema, where) {
  const value = text.default !== null && typeof text.default === 'object' ? text.default[method] : text.default;
  if (value === undefined) return {};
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
      code: { type: 'string', description: 'Error code, e.g. `InvalidUrl`, `InvalidQuery`, `InvalidOptions`, `NoSegment`, `TooBig`.' },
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
        `${desc.path.coordinates.description.trim()}\n\nThe value may end in one of ${formatKeys.map((k) => `\`${k}\``).join(', ')} to select the response format (default \`.json\`).`,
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
        responses: { 200: okResponse, 400: { $ref: '#/components/responses/Error' } },
        ...(getLimits.length ? { 'x-osrm-config': getLimits } : {}),
      },
    };

    if (svc.json) {
      const properties = {};
      const required = [];
      for (const [name, info] of [...svc.json].sort(([a], [b]) => (a < b ? -1 : 1))) {
        if (info.required) required.push(name);
        const text = name === 'coordinates' ? { description: desc.path.coordinates.post_description } : describe(desc, svc.name, name);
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
  return ['boolean', 'integer', 'number', 'null'].includes(schema.type) || (schema.type === 'array' && isClosed(schema.items));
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

function buildCases(spec) {
  const cases = [];
  const resolveRef = (p) => (p.$ref ? spec.components.parameters[p.$ref.split('/').pop()] : p);
  for (const [path, item] of Object.entries(spec.paths)) {
    const service = path.split('/')[1];
    if (item.get && path.endsWith('/{coordinates}')) {
      const params = item.get.parameters.map(resolveRef);
      const coords = params.find((p) => p.name === 'coordinates');
      const add = (parameter, input, accept) => cases.push({ service, method: 'get', parameter, input, accept });
      const example = item.get.description.match(/`GET \/[^/]+\/v\d+\/[^/]+\/([^`]+)`/)[1];
      add('(operation example)', example, true);
      const coordinates = Object.values(coords.examples)[0].value;
      for (const ex of Object.values(coords.examples)) {
        add('coordinates', ex.value, true);
        for (const suffix of coords.schema['x-osrm-format-suffix']) add('format', `${ex.value}${suffix}`, true);
      }
      for (const p of params.filter((x) => x.in === 'query')) {
        add(p.name, `${coordinates}?${p.name}=${String(p.example)}`, true);
        for (const v of documentedValues(p.schema)) add(p.name, `${coordinates}?${p.name}=${v}`, true);
        if (isClosed(p.schema)) add(p.name, `${coordinates}?${p.name}=${UNDOCUMENTED_VALUE}`, false);
      }
    }
    if (item.post) {
      const schema = spec.components.schemas[item.post.requestBody.content['application/json'].schema.$ref.split('/').pop()];
      const add = (parameter, body, accept) => cases.push({ service, method: 'post', parameter, input: JSON.stringify(body), accept });
      add('(operation example)', schema.examples[0], true);
      const coordinates = schema.properties.coordinates.examples[0];
      for (const ex of schema.properties.coordinates.examples) add('coordinates', { coordinates: ex }, true);
      for (const [name, prop] of Object.entries(schema.properties)) {
        if (name === 'coordinates') continue;
        add(name, { coordinates, [name]: prop.examples[0] }, true);
        for (const v of documentedJsonValues(prop)) add(name, { coordinates, [name]: v }, true);
        if (isClosed(prop)) {
          const wrongWord = prop.type === 'array' || prop.anyOf?.some((s) => s.type === 'array') ? [UNDOCUMENTED_VALUE] : UNDOCUMENTED_VALUE;
          add(name, { coordinates, [name]: wrongWord }, false);
        }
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
  const check = process.argv.includes('--check');
  let spec;
  let cases;
  try {
    const desc = YAML.parse(read(DESCRIPTIONS_FILE));
    const model = buildModel();
    checkDescriptions(model, desc);
    if (errors.length === 0) {
      spec = buildSpec(model, desc);
      cases = buildCases(spec);
    }
  } catch (e) {
    if (!(e instanceof ExtractionError)) throw e;
    fail(`extraction failed: ${e.message}\nThe grammar or parser uses a construct scripts/build_openapi.js does not understand yet; extend the generator.`);
  }

  if (errors.length === 0) {
    const header = `# Generated by scripts/build_openapi.js from the osrm-routed sources and ${DESCRIPTIONS_FILE}.\n# Do not edit by hand: run \`npm run openapi\`.\n`;
    const outputs = [
      [SPEC_FILE, header + YAML.stringify(spec, { lineWidth: 0, aliasDuplicateObjects: false })],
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
