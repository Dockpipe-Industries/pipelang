// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
const { pathToFileURL } = require("url");
const navigation = require("./semantic-navigation");
const { fileIdentity, MAX_DOCUMENT_BYTES, MAX_FRAME_BYTES } = require("./protocol");

const TOKEN_TYPES = ["variable", "parameter", "property", "method", "type"];
const TOKEN_MODIFIERS = ["declaration"];

function contains(range, point) {
  const compare = (left, right) => left.line - right.line || left.character - right.character;
  return compare(range.start, point) <= 0 && compare(point, range.end) < 0;
}

function selected(result, fileName, point) {
  return result.symbols.filter((symbol) => symbol.range.file === fileName && contains(symbol.range, point));
}

function localBinding(result, fileName, point) {
  return selected(result, fileName, point).find((symbol) => ["local", "parameter"].includes(symbol.kind) && symbol.definition);
}

function bindingOccurrences(result, binding) {
  return result.symbols.filter((symbol) => ["local", "parameter"].includes(symbol.kind)
    && symbol.definition?.file === binding.definition.file
    && symbol.definition?.start.line === binding.definition.start.line
    && symbol.definition?.start.character === binding.definition.start.character);
}

function location(symbol) {
  return { uri: pathToFileURL(symbol.range.file).toString(), range: { start: symbol.range.start, end: symbol.range.end } };
}

function uniqueLocations(symbols) {
  return [...new Map(symbols.map((symbol) => [JSON.stringify(location(symbol)), location(symbol)])).values()];
}

function canRenameMethod(result, method) {
  if (!method?.rename_safe || result.documentationReferencesComplete === false ||
    result.uncheckedCallerModules?.has(method.module) ||
    !navigation.methodAliases(result, method).every((item) => item.rename_safe))
    return false;

  return !result.documentationReferences?.some(({ target }) =>
    target.file === method.range.file && contains(method.range, target.start));
}

function references(result, fileName, point, includeDeclaration) {
  const binding = localBinding(result, fileName, point);
  if (!binding) {
    const method = navigation.methodAt(result, fileName, point);
    if (!method)
      return [];

    const aliases = navigation.methodAliases(result, method).map((item) => item.id);
    const occurrences = (result.calls || []).filter((call) => aliases.includes(call.definition?.id) || call.targets?.some((id) => aliases.includes(id)));
    if (includeDeclaration)
      occurrences.push({ range: method.range });
    return uniqueLocations(occurrences);
  }

  return uniqueLocations(bindingOccurrences(result, binding).filter((symbol) => includeDeclaration || !symbol.isDeclaration));
}

function prepareRename(result, fileName, point) {
  const binding = localBinding(result, fileName, point);
  if (binding)
    return { range: { start: binding.range.start, end: binding.range.end }, placeholder: binding.name };

  const method = navigation.methodAt(result, fileName, point);
  if (!canRenameMethod(result, method))
    return null;
  const call = result.calls?.find((item) => item.range.file === fileName && contains(item.range, point));
  const range = call?.range || method.range;
  if (range.file !== fileName || !contains(range, point))
    return null;

  return { range: { start: range.start, end: range.end }, placeholder: method.name };
}

function rename(result, fileName, point, newName, documents) {
  // This validates an identifier transport value; only compiler-provided binding
  // identities decide which authored tokens are edited.
  if (!/^[A-Za-z_][A-Za-z0-9_]*$/.test(newName))
    throw new Error("Rename requires a PipeLang identifier");

  const binding = localBinding(result, fileName, point);
  const method = binding ? null : navigation.methodAt(result, fileName, point);
  if (!binding && !canRenameMethod(result, method))
    return null;
  const originalName = binding?.name || method.name;

  // Refuse potential capture. The compiler can later expose a dedicated rename
  // admission query for less conservative capture analysis.
  if (result.symbols.some((symbol) => symbol.name === newName && symbol.name !== originalName &&
    (method || symbol.range.file === fileName)))
    throw new Error("Rename would conflict with an existing compiler-resolved symbol");

  const edits = references(result, fileName, point, true);
  const grouped = new Map();
  for (const edit of edits) {
    if (!grouped.has(edit.uri))
      grouped.set(edit.uri, []);
    grouped.get(edit.uri).push({ range: edit.range, newText: newName });
  }
  const versions = new Map([...documents.values()].map((document) => [fileIdentity(document.uri), document.version]));
  return { documentChanges: [...grouped].map(([uri, changes]) => ({
    textDocument: { uri, version: versions.get(fileIdentity(uri)) ?? null }, edits: changes
  })) };
}

function declarations(result) {
  return [...result.symbols.filter((symbol) => symbol.isDeclaration),
    ...(result.types || []).map((type) => ({ ...type, isDeclaration: true }))];
}

function symbolKind(kind) {
  return { method: 6, field: 8, Class: 5, Record: 23, Enum: 10, Interface: 11 }[kind] || 13;
}

function documentSymbols(result, fileName) {
  const declared = declarations(result).filter((symbol) => symbol.range.file === fileName);
  return [...new Map(declared.map((symbol) => [JSON.stringify([symbol.name, symbol.range]), {
    name: symbol.name, detail: symbol.type,
    kind: symbolKind(symbol.kind),
    range: { start: symbol.range.start, end: symbol.range.end },
    selectionRange: { start: symbol.range.start, end: symbol.range.end }
  }])).values()];
}

function semanticTokens(result, fileName) {
  const ordered = result.symbols.filter((symbol) => symbol.range.file === fileName && symbol.range.start.line === symbol.range.end.line)
    .sort((left, right) => left.range.start.line - right.range.start.line || left.range.start.character - right.range.start.character);
  const data = [];
  let previousLine = 0;
  let previousCharacter = 0;
  let previousEnd = -1;
  for (const symbol of ordered) {
    const { start, end } = symbol.range;
    if (start.line === previousLine && start.character < previousEnd)
      continue;

    const type = { local: 0, parameter: 1, field: 2, method: 3, "inferred-type": 4 }[symbol.kind];
    if (type === undefined)
      continue;

    const deltaLine = start.line - previousLine;
    data.push(deltaLine, deltaLine === 0 ? start.character - previousCharacter : start.character,
      end.character - start.character, type, symbol.isDeclaration ? 1 : 0);
    previousLine = start.line;
    previousCharacter = start.character;
    previousEnd = end.character;
  }
  return { data };
}

function inlayHints(result, fileName, requestedRange) {
  const inferred = new Map();
  for (const symbol of result.symbols) {
    if (symbol.kind !== "inferred-type" || symbol.range.file !== fileName)
      continue;

    const declaration = result.symbols.find((item) => item.isDeclaration && item.range.file === symbol.definition?.file
      && item.range.start.line === symbol.definition?.start.line && item.range.start.character === symbol.definition?.start.character);
    const position = declaration?.range.end || symbol.range.end;
    if (requestedRange && !contains(requestedRange, position))
      continue;

    const key = JSON.stringify(position);
    const hint = inferred.get(key) || { position, types: new Set() };
    hint.types.add(symbol.type);
    inferred.set(key, hint);
  }

  const hints = [...inferred.values()].map((hint) => ({ position: hint.position,
    label: `: ${[...hint.types].join(" | ")}`, kind: 1, paddingLeft: true }));
  const parameters = new Map();
  for (const call of result.calls || []) {
    if (call.range.file !== fileName)
      continue;

    for (const [index, argument] of call.arguments.entries()) {
      const name = call.signature?.parameters?.[index]?.name;
      if (!name || (requestedRange && !contains(requestedRange, argument.start)))
        continue;

      const key = JSON.stringify(argument.start);
      const hint = parameters.get(key) || { position: argument.start, names: new Set() };
      hint.names.add(name);
      parameters.set(key, hint);
    }
  }

  for (const hint of parameters.values())
    hints.push({ position: hint.position, label: `${[...hint.names].join(" | ")}:`, kind: 2, paddingRight: true });

  return hints.sort((left, right) => left.position.line - right.position.line ||
    left.position.character - right.position.character || left.kind - right.kind);
}

function foldingRanges(result, fileName) {
  const ranges = new Map();
  for (const symbol of result.symbols) {
    if (!symbol.isDeclaration || symbol.kind !== "method" || symbol.range.file !== fileName || !symbol.scope)
      continue;
    if (symbol.scope.end.line <= symbol.scope.start.line)
      continue;

    const range = { startLine: symbol.scope.start.line, endLine: symbol.scope.end.line };
    ranges.set(JSON.stringify(range), range);
  }
  return [...ranges.values()];
}

function applyChanges(text, changes) {
  let decodedUnits = 0;
  function offset(position) {
    if (!Number.isSafeInteger(position?.line) || position.line < 0 || !Number.isSafeInteger(position.character)
      || position.character < 0)
      throw new Error("Invalid incremental document position");

    let start = 0;
    for (let line = 0; line < position.line; ++line) {
      const newline = text.indexOf("\n", start);
      if (newline < 0)
        throw new Error("Incremental change line exceeds document");
      start = newline + 1;
    }
    let end = text.indexOf("\n", start);
    if (end < 0)
      end = text.length;
    if (end > start && text[end - 1] === "\r")
      --end;
    if (position.character > end - start)
      throw new Error("Incremental change character exceeds document line");

    return start + position.character;
  }

  for (const change of changes) {
    if (typeof change.text !== "string")
      throw new Error("Incremental change requires text");
    if (!change.range) {
      text = change.text;
    } else {
      decodedUnits += text.length;
      if (decodedUnits > 16 * MAX_FRAME_BYTES)
        throw new Error("Incremental change batch exceeds its processing limit");

      const start = offset(change.range.start);
      const end = offset(change.range.end);
      if (end < start)
        throw new Error("Incremental range is reversed");

      text = text.slice(0, start) + change.text + text.slice(end);
    }
    if (Buffer.byteLength(text, "utf8") > MAX_DOCUMENT_BYTES + MAX_FRAME_BYTES)
      throw new Error("Incremental change batch exceeds its working byte limit");
  }
  if (Buffer.byteLength(text, "utf8") > MAX_DOCUMENT_BYTES)
    throw new Error("Incremental document exceeds 1 MiB limit");

  return text;
}

module.exports = { TOKEN_TYPES, TOKEN_MODIFIERS, selected, references, prepareRename, rename, declarations, symbolKind, documentSymbols,
  semanticTokens, inlayHints, foldingRanges, applyChanges };
