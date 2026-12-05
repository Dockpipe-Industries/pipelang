// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
const { pathToFileURL } = require("url");

function compare(left, right) {
  return left.line - right.line || left.character - right.character;
}

function contains(range, point) {
  return range && compare(range.start, point) <= 0 && compare(point, range.end) <= 0;
}

function location(range) {
  return { uri: pathToFileURL(range.file).toString(), range: { start: range.start, end: range.end } };
}

function methodAt(result, fileName, point) {
  const call = result.calls?.find((item) => item.range.file === fileName && contains(item.range, point));
  const symbol = result.symbols.find((item) => item.range.file === fileName && contains(item.range, point) && item.callable);
  const identity = call?.definition?.id || symbol?.callable;
  return result.methods?.find((item) => item.id === identity)
    || result.methods?.find((item) => item.range.file === fileName && contains(item.range, point));
}

function methodAliases(result, method) {
  return (result.methods || []).filter((candidate) => candidate.source_id && method.source_id
    ? candidate.source_id === method.source_id
    : candidate.range.file === method.range.file && compare(candidate.range.start, method.range.start) === 0);
}

function typeDefinition(result, fileName, point) {
  const symbol = result.symbols.find((item) => item.range.file === fileName && contains(item.range, point));
  if (symbol?.typeDefinition)
    return location(symbol.typeDefinition);

  const type = result.types?.find((item) => item.range.file === fileName && contains(item.range, point));
  return type ? location(type.range) : null;
}

function implementation(result, fileName, point) {
  const method = methodAt(result, fileName, point);
  return method ? (method.implementations || []).map((item) => location(item.range)) : [];
}

function signatureHelp(result, fileName, point) {
  const calls = (result.calls || []).filter((item) => item.range.file === fileName
    && item.openParen && item.closeParen && compare(item.openParen, point) <= 0 && compare(point, item.closeParen) <= 0);
  calls.sort((left, right) => compare(right.openParen, left.openParen));
  const call = calls[0];
  if (!call?.signature)
    return null;

  const parameters = call.signature.parameters.map((item) => ({ label: `${item.type} ${item.name}` }));
  let activeParameter = 0;
  for (let index = 0; index < (call.arguments || []).length; ++index) {
    if (compare(call.arguments[index].start, point) <= 0)
      activeParameter = index;
  }
  return { signatures: [{ label: `${call.signature.return_type} ${call.signature.name}(${parameters.map((item) => item.label).join(", ")})`, parameters }],
    activeSignature: 0, activeParameter: Math.min(activeParameter, Math.max(0, parameters.length - 1)) };
}

function hierarchyItem(method, result) {
  return { name: method.name, kind: method.constructor ? 9 : 6, detail: method.owner,
    uri: pathToFileURL(method.range.file).toString(),
    range: { start: method.extent?.start || method.range.start, end: method.extent?.end || method.range.end },
    selectionRange: { start: method.range.start, end: method.range.end }, data: { id: method.id, ids: methodAliases(result, method).map((item) => item.id) } };
}

function prepareCallHierarchy(result, fileName, point) {
  const method = methodAt(result, fileName, point);
  return method ? [hierarchyItem(method, result)] : [];
}

function callHierarchy(result, item, incoming) {
  const identities = item?.data?.ids || (item?.data?.id ? [item.data.id] : []);
  if (identities.length === 0)
    return [];

  const calls = (result.calls || []).filter((call) => incoming
    ? call.targets?.some((id) => identities.includes(id)) || identities.includes(call.definition?.id)
    : identities.includes(call.caller));
  const grouped = new Map();
  for (const call of calls) {
    const identities = incoming ? [call.caller] : [...new Set([...(call.targets || []), call.definition?.id].filter(Boolean))];
    for (const target of identities) {
      const method = result.methods?.find((candidate) => candidate.id === target);
      if (!method)
        continue;

      const key = method.source_id || method.id;
      const group = grouped.get(key) || { [incoming ? "from" : "to"]: hierarchyItem(method, result), fromRanges: [] };
      const range = { start: call.range.start, end: call.range.end };
      if (!group.fromRanges.some((current) => JSON.stringify(current) === JSON.stringify(range)))
        group.fromRanges.push(range);
      grouped.set(key, group);
    }
  }
  return [...grouped.values()];
}

module.exports = { typeDefinition, implementation, signatureHelp, prepareCallHierarchy, callHierarchy, methodAt, methodAliases };
