// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
import type * as M from "./analysis";
import type * as L from "vscode-languageserver-types";
import { pathToFileURL } from "url";
import { documentationMarkdown, documentationText } from "./api-documentation";

function compare(left: L.Position, right: L.Position) {
  return left.line - right.line || left.character - right.character;
}

function contains(range: L.Range, point: L.Position) {
  return range && compare(range.start, point) <= 0 && compare(point, range.end) <= 0;
}

function containsToken(range: L.Range, point: L.Position) {
  return range && compare(range.start, point) <= 0 && compare(point, range.end) < 0;
}

function location(range: M.FileRange) {
  return { uri: pathToFileURL(range.file).toString(), range: { start: range.start, end: range.end } };
}

function methodAt(result: M.Analysis, fileName: string, point: L.Position) {
  const call = result.calls?.find((item) => item.range.file === fileName && contains(item.range, point));
  const symbol = result.symbols.find((item) => item.range.file === fileName && contains(item.range, point) && item.callable);
  const identity = call?.definition?.id || symbol?.callable;
  return result.methods?.find((item) => item.id === identity)
    || result.methods?.find((item) => item.range.file === fileName && contains(item.range, point));
}

function methodAliases(result: M.Analysis, method: M.Method) {
  return (result.methods || []).filter((candidate) => candidate.source_id && method.source_id
    ? candidate.source_id === method.source_id
    : candidate.range.file === method.range.file && compare(candidate.range.start, method.range.start) === 0);
}

function typeDefinition(result: M.Analysis, fileName: string, point: L.Position) {
  const symbol = result.symbols.find((item) => item.range.file === fileName && contains(item.range, point));
  if (symbol?.typeDefinition)
    return location(symbol.typeDefinition);

  const type = result.types?.find((item) => item.range.file === fileName && contains(item.range, point));
  return type ? location(type.range) : null;
}

function implementation(result: M.Analysis, fileName: string, point: L.Position) {
  const method = methodAt(result, fileName, point);
  return method ? (method.implementations || []).map((item) => location(item.range)) : [];
}

function documentationDefinition(result: M.Analysis, fileName: string, point: L.Position) {
  return result.documentationReferences?.find((item) =>
    item.range.file === fileName && containsToken(item.range, point))?.target;
}

function signatureLabel(signature: M.Signature, parameters: L.ParameterInformation[]) {
  const name = signature.qualified_name || signature.name;
  const declaration = `${name}(${parameters.map((item) => item.label).join(", ")})`;
  return signature.kind === "constructor" ? declaration : `${signature.return_type} ${declaration}`;
}

function signatureParameters(signature: M.Signature): L.ParameterInformation[] {
  return signature.parameters.map((parameter) => ({ label: `${parameter.type} ${parameter.name}` }));
}

function sameCheckedCall(left: M.Call, right: M.Call, label: string) {
  if (left.callable === right.callable)
    return true;

  // Object and value projections can share the same authored declaration and signature.
  const definition = left.definition;
  return definition && definition.path === right.definition?.path &&
    definition.offset === right.definition.offset &&
    label === signatureLabel(right.signature, signatureParameters(right.signature));
}

function declarationLabel(declaration: M.Declaration) {
  const { kind, owner, type } = declaration;
  if (kind === "method" || kind === "constructor") {
    const qualifiedName = kind === "constructor" ? owner : declaration.signature.split("(", 1)[0];
    const signature = { qualified_name: qualifiedName, return_type: type, parameters: declaration.parameters, kind };
    return `(${kind}) ${signatureLabel(signature, signatureParameters(signature))}`;
  }
  if (!owner)
    return `${kind} ${declaration.signature}`;

  return `(${kind}) ${type} ${declaration.signature}`;
}

function hover(result: M.Analysis, fileName: string, point: L.Position) {
  const atPoint = (item: M.Located) => item.range?.file === fileName && containsToken(item.range, point);
  const calls = (result.calls || []).filter(atPoint);
  const methods = (result.methods || []).filter(atPoint);
  const symbols = result.symbols.filter((item) =>
    (!item.range?.file || item.range.file === fileName) && containsToken(item.range, point));
  const type = (result.types || []).find(atPoint);
  const declaration = result.documentationDeclarations?.find(atPoint);
  const typeUse = symbols.find((item) => item.kind === "type-use");
  const callable = calls.length ? calls : methods;

  let range;
  let facts;
  let documentation: M.Documentation | undefined;
  if (declaration && calls.length === 0) {
    range = declaration.range;
    facts = [declarationLabel(declaration)];
    documentation = declaration.documentation;
  } else if (callable.length) {
    range = callable[0].range;
    facts = callable.map((item) => {
      const signature = "signature" in item ? item.signature : item;
      return `(${signature.kind || "method"}) ${signatureLabel(signature, signatureParameters(signature))}`;
    });
    documentation = callable[0].documentation;
    if (!callable.every((item) => item.documentation === documentation))
      documentation = undefined;
  } else if (type) {
    range = type.range;
    const typeParameters = type.type_parameters || [];
    const suffix = typeParameters.length ? `<${typeParameters.join(", ")}>` : "";
    facts = [`${type.kind} ${type.id}${suffix}`];
    documentation = type.documentation;
  } else if (typeUse?.definition?.kind) {
    range = typeUse.range;
    facts = [`${typeUse.definition.kind} ${typeUse.type}`];
    documentation = typeUse.documentation;
  } else if (symbols.length) {
    range = symbols[0].range;
    facts = symbols.map((item) => `${item.type} ${item.name}`);
  } else {
    return null;
  }

  const text = [...new Set(facts)].join("\n");
  const body = documentation && documentationMarkdown(documentation, true);
  const contents = body
    ? { kind: "markdown", value: `\`\`\`pipelang\n${text}\n\`\`\`\n\n${body}` }
    : { kind: "plaintext", value: text };
  return { contents, range: { start: range.start, end: range.end } };
}

function signatureHelp(result: M.Analysis, fileName: string, point: L.Position) {
  const calls = (result.calls || []).filter((item) => item.range.file === fileName
    && item.openParen && item.closeParen && compare(item.openParen, point) <= 0 && compare(point, item.closeParen) <= 0);
  calls.sort((left, right) => compare(right.openParen!, left.openParen!));
  const call = calls[0];
  if (!call?.signature)
    return null;

  const parameters = signatureParameters(call.signature);
  const label = signatureLabel(call.signature, parameters);
  // Closed generic bodies can project different overloads at one authored position.
  if (calls.some((item) => compare(item.openParen!, call.openParen!) === 0 && !sameCheckedCall(call, item, label)))
    return null;

  const signature: L.SignatureInformation = { label, parameters };
  if (call.documentation) {
    const body = documentationMarkdown(call.documentation, false);
    if (body)
      signature.documentation = { kind: "markdown", value: body };
    for (const [index, parameter] of call.signature.parameters.entries()) {
      const description = call.documentation.parameters?.[parameter.name];
      if (typeof description === "string" && description)
        parameters[index].documentation = documentationText(description);
    }
  }
  const argumentStarts = call.argumentStarts || (call.arguments || []).map((argument) => argument.start);
  let activeParameter = 0;
  for (let index = 0; index < argumentStarts.length; ++index) {
    if (compare(argumentStarts[index], point) <= 0)
      activeParameter = index;
  }
  return { signatures: [signature], activeSignature: 0, activeParameter };
}

function hierarchyItem(method: M.Method, result: M.Analysis, analysisUri: string) {
  return { name: method.name, kind: method.constructor ? 9 : 6, detail: method.owner,
    uri: pathToFileURL(method.range.file).toString(),
    range: { start: method.extent?.start || method.range.start, end: method.extent?.end || method.range.end },
    selectionRange: { start: method.range.start, end: method.range.end },
    data: { id: method.id, ids: methodAliases(result, method).map((item) => item.id), analysisUri } };
}

function prepareCallHierarchy(result: M.Analysis,
  fileName: string,
  point: L.Position,
  analysisUri: string) {
  const method = methodAt(result, fileName, point);
  return method ? [hierarchyItem(method, result, analysisUri)] : [];
}

function callHierarchy(result: M.Analysis,
  item: { data?: { id?: string; ids?: string[] } },
  incoming: boolean,
  analysisUri: string) {
  const identities = item?.data?.ids || (item?.data?.id ? [item.data.id] : []);
  if (identities.length === 0)
    return [];

  const calls = (result.calls || []).filter((call) => incoming
    ? call.targets?.some((id) => identities.includes(id)) || (call.definition && identities.includes(call.definition.id))
    : identities.includes(call.caller));
  type Item = ReturnType<typeof hierarchyItem>;
  const grouped = new Map<string, { from?: Item; to?: Item; fromRanges: L.Range[] }>();
  for (const call of calls) {
    const identities = incoming ? [call.caller] : [...new Set([...(call.targets || []), call.definition?.id].filter(Boolean))];
    for (const target of identities) {
      const method = result.methods?.find((candidate) => candidate.id === target);
      if (!method)
        continue;

      const key = method.source_id || method.id;
      let group = grouped.get(key);
      if (!group) {
        group = { fromRanges: [] };
        group[incoming ? "from" : "to"] = hierarchyItem(method, result, analysisUri);
      }
      const range = { start: call.range.start, end: call.range.end };
      if (!group.fromRanges.some((current) => JSON.stringify(current) === JSON.stringify(range)))
        group.fromRanges.push(range);
      grouped.set(key, group);
    }
  }
  return [...grouped.values()];
}

export {
  typeDefinition, implementation, documentationDefinition, hover, signatureHelp,
  prepareCallHierarchy, callHierarchy, methodAt, methodAliases
};
